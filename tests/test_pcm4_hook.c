#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <time.h>
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>
static int connect_mode,select_calls;
static unsigned long fake_ms;
static int listener_mode;
static int checked_socket(int family,int type,int protocol)
{
    if(listener_mode==1 && family==AF_INET6){errno=EAFNOSUPPORT;return -1;}
    return socket(family,type,protocol);
}
static int checked_setsockopt(int fd,int level,int option,const void *value,socklen_t size)
{
    if(listener_mode==2 && level==IPPROTO_IPV6 && option==IPV6_V6ONLY){errno=EINVAL;return -1;}
    return setsockopt(fd,level,option,value,size);
}
static int checked_connect(int fd,const struct sockaddr *address,socklen_t size)
{
    assert(fcntl(fd,F_GETFL,0)&O_NONBLOCK);
    if(!connect_mode)return connect(fd,address,size);
    errno=connect_mode==6?ECONNREFUSED:EINPROGRESS;return -1;
}
static int checked_select(int n,fd_set *r,fd_set *w,fd_set *e,struct timeval *t)
{
    if(!connect_mode)return select(n,r,w,e,t);
    select_calls++;
    if(connect_mode==4 && select_calls==1){errno=EINTR;return -1;}
    return connect_mode==1?0:1;
}
static int checked_sockopt(int fd,int level,int option,void *value,socklen_t *size)
{
    if(!connect_mode)return getsockopt(fd,level,option,value,size);
    assert(level==SOL_SOCKET && option==SO_ERROR && *size==sizeof(int));
    *(int *)value=connect_mode==2?ECONNREFUSED:0;return 0;
}
static int checked_clock(clockid_t id,struct timespec *value)
{
    if(!connect_mode)return clock_gettime(id,value);
    fake_ms+=200;value->tv_sec=(time_t)(fake_ms/1000);
    value->tv_nsec=(long)(fake_ms%1000)*1000000;return 0;
}
static void *lookup_next,*lookup_module,*lookup_global;
static void *checked_dlsym(void *scope,const char *name)
{
    assert(!strcmp(name,"AirPlayReceiverSessionTearDown"));
    if(scope==RTLD_NEXT)return lookup_next;
    if(scope==RTLD_DEFAULT)return lookup_global;
    assert(scope==(void *)123);return lookup_module;
}
#define dlsym checked_dlsym
#define socket checked_socket
#define setsockopt checked_setsockopt
#define connect checked_connect
#define select checked_select
#define getsockopt checked_sockopt
#define clock_gettime checked_clock
#define pcm4_command_get_status hook_test_status
#define pcm4_command_hide hook_test_hide
#define pcm4_command_keyframe hook_test_keyframe
#define pcm4_command_enqueue hook_test_enqueue
#define pcm4_command_cancel hook_test_cancel
#define pcm4_command_complete hook_test_complete
#define pcm4_command_release hook_test_release
#define pcm4_command_nudge hook_test_nudge
#define setup_hook actual_setup_hook
#define start_hook actual_start_hook
#define PCM4_HOST_TEST 1
#define PCM4_HOOK_TEST 1
#include "../native/pcm4_airplay_hook.c"
#undef setup_hook
#undef start_hook
void hook_test_status(struct pcm4_command_status *status){memset(status,0,sizeof(*status));}
static void *queued_session;
void hook_test_hide(void *session){if(queued_session==session)queued_session=NULL;}
static unsigned keyframe_requests;
void hook_test_keyframe(void){pthread_mutex_lock(&lock);keyframe_requests++;pthread_mutex_unlock(&lock);}
int hook_test_enqueue(void *session){queued_session=session;return 0;}
void hook_test_cancel(void *session){if(queued_session==session)queued_session=NULL;}
void hook_test_release(void *session){hook_test_cancel(session);}
void hook_test_complete(uintptr_t token,int status){(void)token;(void)status;}
static int nudge_result;
static unsigned nudge_calls;
int hook_test_nudge(void){nudge_calls++;return nudge_result;}
static void drain_command(void)
{void *session=queued_session;queued_session=NULL;if(session)dispatch_projection(session,1,ALT111_CMD_SHOW,0,configured_layout());}
static Status setup_hook(void *session,CF request,CF *response)
{Status result=actual_setup_hook(session,request,response);drain_command();return result;}
static Status start_hook(void *session,void *info)
{Status result=actual_start_hook(session,info);drain_command();return result;}
#include <assert.h>
/* Retaining synthetic CF implementation: exercises actual hook dictionary
 * ownership and stock delegation without loading a firmware library. */
struct value {unsigned refs,kind,count;char *text;int64_t number;CF keys[128],values[128];};
static unsigned live,stock_calls,commands,profile_info_cases,input_info_cases;
static char last_command_url[192];
static unsigned last_command_layout=PCM4_CLUSTER_UNKNOWN;
static unsigned open_test_descriptors(void)
{
    int fd;unsigned count=0;
    /* All descriptors accepted by the hook must be below FD_SETSIZE. */
    for(fd=0;fd<FD_SETSIZE;fd++)if(fcntl(fd,F_GETFD)>=0)count++;
    return count;
}
static Status setup_error,security_error,start_error,info_error;
static int fail_creation=-1;
static unsigned creation_calls;
static CF retained(CF v){if(v)((struct value *)v)->refs++;return v;}
static void released(CF v)
{struct value *p=(void *)v;unsigned i;if(!p)return;assert(p->refs);if(--p->refs)return;for(i=0;i<p->count;i++){if(p->kind==2)released(p->keys[i]);released(p->values[i]);}free(p->text);free(p);live--;}
static struct value *make(unsigned kind)
{struct value *p=calloc(1,sizeof(*p));assert(p);p->refs=1;p->kind=kind;live++;return p;}
static struct value *maybe_make(unsigned kind)
{unsigned at=creation_calls++;if(fail_creation>=0 && at==(unsigned)fail_creation)return NULL;return make(kind);}
static CF text_new(void *a,const char *text,uint32_t enc)
{struct value *p=maybe_make(1);(void)a;(void)enc;if(!p)return NULL;p->text=strdup(text);assert(p->text);return p;}
static unsigned long kind(CF p){return ((struct value *)p)->kind;}
static unsigned long dictionary_kind(void){return 2;}
static unsigned long array_kind(void){return 3;}
static Index count(CF p){return ((struct value *)p)->count;}
static int equal(CF a,CF b)
{return a==b || (kind(a)==1 && kind(b)==1 && !strcmp(((struct value *)a)->text,((struct value *)b)->text));}
static unsigned char cf_equal(CF a,CF b){return (unsigned char)equal(a,b);}
static Status inbound_stock(void *s,uint32_t flags,CF command,CF qualifier,CF params,CF *out)
{(void)s;(void)flags;(void)command;(void)qualifier;(void)params;(void)out;return -6714;}
static CF lookup(CF d,CF key)
{const struct value *p=d;unsigned i;for(i=0;i<p->count;i++)if(equal(p->keys[i],key))return p->values[i];return NULL;}
static CF raw_lookup(CF d,const char *name)
{struct value key={0};key.kind=1;key.text=(char *)name;return lookup(d,&key);}
static void set_value(Mutable d,CF key,CF v)
{struct value *p=d;unsigned i;for(i=0;i<p->count;i++)if(equal(p->keys[i],key)){retained(v);released(p->values[i]);p->values[i]=v;return;}assert(p->count<128);p->keys[p->count]=retained(key);p->values[p->count++]=retained(v);}
static void remove_value(Mutable d,CF key)
{struct value *p=d;unsigned i;for(i=0;i<p->count;i++)if(equal(p->keys[i],key)){released(p->keys[i]);released(p->values[i]);p->count--;p->keys[i]=p->keys[p->count];p->values[i]=p->values[p->count];return;}}
static void all_keys(CF d,const void **keys,const void **values)
{const struct value *p=d;memcpy(keys,p->keys,p->count*sizeof(CF));memcpy(values,p->values,p->count*sizeof(CF));}
static CF element(CF a,Index n){const struct value *p=a;assert(n>=0 && n<(Index)p->count);return p->values[n];}
static void append_value(Mutable a,CF v){struct value *p=a;assert(p->count<128);p->values[p->count++]=retained(v);}
static int64_t get_integer(CF d,CF key,Status *error)
{const struct value *v=lookup(d,key);*error=(!v || v->kind!=4)?-1:0;return *error?0:v->number;}
static void set_integer(Mutable d,CF key,int64_t n)
{struct value *p=make(4);p->number=n;set_value(d,key,p);released(p);}
static Mutable new_dictionary(void *a,Index n,const void *k,const void *v)
{(void)a;(void)n;(void)k;(void)v;return maybe_make(2);}
static Mutable new_array(void *a,Index n,const void *v)
{(void)a;(void)n;(void)v;return maybe_make(3);}
/* A binary CFData surrogate and OEM-generator fault injection. */
static const unsigned char test_knob_bytes[]={0x05,0x01,0x09,0x08,0xa1,0x01,0xc0};
static int knob_failure;
static CF data_new(void *allocator,const unsigned char *bytes,Index n)
{
    struct value *p=maybe_make(6);(void)allocator;if(!p)return NULL;
    p->text=malloc((size_t)n);assert(p->text);memcpy(p->text,bytes,(size_t)n);p->number=n;return p;
}
static Status knob_new(unsigned char **bytes,size_t *n,const unsigned char *flags)
{
    assert(flags && flags[0]==0 && flags[1]==1);
    *n=knob_failure==3?4097:sizeof(test_knob_bytes);
    if(knob_failure==2)return 0;
    *bytes=malloc(*n);assert(*bytes);
    memcpy(*bytes,test_knob_bytes,sizeof(test_knob_bytes));
    if(knob_failure==4)*n=0;
    return knob_failure==1?-1:0;
}
static CF stock_response;
static Status security_stock(void *s,const unsigned char *key,const unsigned char *iv)
{(void)s;(void)key;(void)iv;return security_error;}
static Status start_stock(void *s,void *info){(void)s;(void)info;return start_error;}
static Status command_stock(void *s,CF request,void (*callback)(Status,CF,void *),void *opaque)
{(void)s;(void)callback;(void)opaque;assert(raw_lookup(request,"type") && raw_lookup(request,"params"));
 assert(!pthread_mutex_trylock(&life));pthread_mutex_unlock(&life);
 assert(!start_hook(NULL,NULL)); /* Synchronous stock reentry must not deadlock. */
 {const struct value *url=raw_lookup(raw_lookup(request,"params"),"url");if(url) {assert(url->kind==1);snprintf(last_command_url,sizeof(last_command_url),"%s",url->text);last_command_layout=!strcmp(url->text,layout_url(PCM4_CLUSTER_MAP_ONLY))?PCM4_CLUSTER_MAP_ONLY:!strcmp(url->text,layout_url(PCM4_CLUSTER_CARD_ONLY))?PCM4_CLUSTER_CARD_ONLY:PCM4_CLUSTER_MAP_CARD;}}
 commands++;return 0;}
static unsigned teardown_calls,teardown_aux,teardown_session_refs;
static void *teardown_session_check;
static void (*teardown_probe)(void *,CF);
static void teardown_stock(void *s,CF request,Status reason,Boolean *done)
{CF a=request?raw_lookup(request,"streams"):NULL;unsigned i;(void)reason;teardown_calls++;teardown_aux=0;
 if(teardown_probe)teardown_probe(s,request);
 /* Stock frees session fields (AirTunesClock) here: the session must be alive. */
 if(s && s==teardown_session_check)teardown_session_refs=((const struct value *)s)->refs;
 if(a && kind(a)==3)for(i=0;i<(unsigned)count(a);i++) {
     CF d=element(a,(Index)i),v=kind(d)==2?raw_lookup(d,"type"):NULL;
     if(v && ((const struct value *)v)->number==111)teardown_aux++;
 }if(done)*done=1;}
static uint64_t expected_connection_id=123;
static unsigned char derived_master;
static void derive_stub(const void *master_key,size_t n,uint64_t id,unsigned char *key,unsigned char *iv)
{assert(n==16 && id==expected_connection_id);derived_master=*(const unsigned char *)master_key;memcpy(key,master_key,16);memset(iv,0,16);}
static int cipher_init(void *ctx,const unsigned char *key,const unsigned char *iv)
{(void)ctx;(void)key;(void)iv;return 0;}
static int cipher_update(void *ctx,const void *input,size_t n,void *out)
{(void)ctx;memmove(out,input,n);return 0;}
static void cipher_final(void *ctx){(void)ctx;}

static CF info_stock(void *session,CF p,unsigned char *mac,Status *e)
{(void)session;(void)p;(void)mac;*e=info_error;stock_calls++;return retained(stock_response);}
static Status setup_stock(void *session,CF req,CF *out)
{(void)session;(void)req;stock_calls++;*out=retained(stock_response);return setup_error;}
/* Direct test phone uses a normal blocking connect; connect_output remains
 * instrumented above to verify its nonblocking setup. */
#undef connect
static unsigned phone_port(void)
{
    struct sockaddr_storage address;socklen_t size=sizeof(address);
    assert(!getsockname(listener,(struct sockaddr *)&address,&size));
    return ntohs(address.ss_family==AF_INET6?((struct sockaddr_in6 *)&address)->sin6_port:((struct sockaddr_in *)&address)->sin_port);
}
static void await_receiver(int connected)
{
    uint64_t until=now_ms()+3000;struct timespec delay={0,1000000};int okay;
    do {pthread_mutex_lock(&lock);okay=connected?client>=0:!worker_live;pthread_mutex_unlock(&lock);
        if(okay)return;nanosleep(&delay,NULL);
    }while(now_ms()<until);assert(!"receiver state deadline");
}
static void receiver_network_test(void)
{
    int phone;uint64_t began;struct timespec delay={11,0};struct sockaddr_in6 v6;struct sockaddr_in v4;
    /* Real elapsed delay, not a fake clock: the old listener closed at10s. */
    nanosleep(&delay,NULL);assert(receiver_available());
    memset(&v6,0,sizeof(v6));v6.sin6_family=AF_INET6;v6.sin6_addr=in6addr_loopback;v6.sin6_port=htons(phone_port());
    phone=socket(AF_INET6,SOCK_STREAM,0);assert(phone>=0);
    assert(!connect(phone,(struct sockaddr *)&v6,sizeof(v6)));await_receiver(1);close(phone);await_receiver(0);
    assert(worker_started && !receiver_available());stop_receiver();assert(!worker_started);
    {
        int reserved[4];unsigned i;uint64_t before;
        for(i=0;i<4;i++){
            reserved[i]=pcm4_port_bind(AF_INET6,pcm4_aux_ports[i],1);
            assert(reserved[i]>=0);
            if(i<3){assert(start_receiver(123,NULL)==pcm4_aux_ports[i+1]);stop_receiver();}
        }
        before=generation;
        assert(start_receiver(123,NULL)<0 && errno==EADDRINUSE);
        assert(generation==before && !worker_started && listener<0);
        assert(pcm4_port_bind(AF_INET,6031,1)<0 && errno==EACCES);
        assert(pcm4_port_bind(AF_INET,65502,1)<0 && errno==EACCES);
        for(i=0;i<4;i++)close(reserved[i]);
        puts("PASS: busy-port fallback6000->7001->7100->6200; all busy fail without worker/generation; blocked ports rejected");
    }
    /* IPv6 socket failure and denied dual-stack option both fall back to IPv4. */
    for(listener_mode=1;listener_mode<=2;listener_mode++) {
        assert(start_receiver(123,NULL)>0);
        memset(&v4,0,sizeof(v4));v4.sin_family=AF_INET;v4.sin_addr.s_addr=htonl(INADDR_LOOPBACK);v4.sin_port=htons(phone_port());
        phone=socket(AF_INET,SOCK_STREAM,0);assert(phone>=0);
        assert(!connect(phone,(struct sockaddr *)&v4,sizeof(v4)));await_receiver(1);close(phone);
        began=now_ms();stop_receiver();assert(now_ms()-began<1000 && !worker_started);
    }
    listener_mode=0;assert(start_receiver(123,NULL)>0);
    pthread_mutex_lock(&lock);test_disabled=1;pthread_mutex_unlock(&lock);
    began=now_ms();await_receiver(0);assert(now_ms()-began<1000 && worker_started);
    stop_receiver();pthread_mutex_lock(&lock);test_disabled=0;pthread_mutex_unlock(&lock);
    assert(start_receiver(123,NULL)>0);began=now_ms();stop_receiver();assert(now_ms()-began<1000);
    assert(start_receiver(123,NULL)>0);
    v4.sin_port=htons(phone_port());phone=socket(AF_INET,SOCK_STREAM,0);assert(phone>=0);
    assert(!connect(phone,(struct sockaddr *)&v4,sizeof(v4)));await_receiver(1);
    {unsigned char partial[8]={0};assert(send(phone,partial,sizeof(partial),0)==sizeof(partial));}
    began=now_ms();stop_receiver();assert(now_ms()-began<1000);close(phone);
    assert(start_receiver(123,NULL)>0);
    puts("PASS: real IPv6 connect after11s, IPv4 fallback on socket/dual-stack-option failure, disable/stop while waiting and ended-worker join ownership");
}
static void screen_packet(int fd,unsigned opcode,const unsigned char *body,size_t n)
{
    unsigned char header[128]={0};header[0]=(unsigned char)n;header[1]=(unsigned char)(n>>8);header[2]=(unsigned char)(n>>16);header[3]=(unsigned char)(n>>24);header[4]=(unsigned char)opcode;
    assert(!transfer(fd,header,128,1));assert(!transfer(fd,(void *)body,n,1));
}
static int accept_with_timeout(int server)
{
    fd_set reads;struct timeval timeout={5,0};
    FD_ZERO(&reads);FD_SET(server,&reads);assert(select(server+1,&reads,NULL,NULL,&timeout)==1);
    return accept(server,NULL,NULL);
}
static void verify_packet(int fd,unsigned opcode,const unsigned char *body,size_t n)
{
    unsigned char header[128],received[64];assert(n<=sizeof(received));
    assert(!transfer(fd,header,128,0));assert(header[4]==opcode);
    assert(((size_t)header[0]|(size_t)header[1]<<8)==n);
    assert(!transfer(fd,received,n,0));assert(!memcmp(received,body,n));
}
static void verify_au(int fd)
{
    unsigned char header[8],body[64];size_t n;
    assert(!transfer(fd,header,8,0) && !memcmp(header,"P4AU",4));
    n=(size_t)header[4]|(size_t)header[5]<<8|(size_t)header[6]<<16|(size_t)header[7]<<24;
    assert(n && n<=sizeof(body) && !transfer(fd,body,n,0));
    assert(!memcmp(body,"\0\0\0\1",4));
}
static void receiver_reconnect_test(void)
{
    static const unsigned char config[]={1,66,0,30,255,225,0,2,0x67,0,1,0,2,0x68,0};
    static const unsigned char idr[]={0,0,0,2,0x65,0xaa};
    struct sockaddr_in address;socklen_t size=sizeof(address);int phone,server,consumer,yes=1;unsigned i;
    struct linger reset={1,0};struct timespec delay={0,100000000};
    (void)size;memset(&address,0,sizeof(address));address.sin_family=AF_INET;address.sin_port=htons(phone_port());address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    phone=socket(AF_INET,SOCK_STREAM,0);assert(phone>=0);assert(!connect(phone,(struct sockaddr *)&address,sizeof(address)));
    {unsigned char metadata[128]={0};struct timespec quiet={11,0};metadata[4]=1;
     assert(send(phone,metadata,8,0)==8);nanosleep(&quiet,NULL);
     assert(receiver_available());assert(send(phone,metadata+8,120,0)==120);}
    /* Returned MU1476 trace: first packet is CONFIG with zero body. Audi
     * ignores it. Exercise FRAME too without touching AES/config/readiness. */
    screen_packet(phone,1,NULL,0);screen_packet(phone,0,NULL,0);
    screen_packet(phone,42,idr,sizeof(idr));screen_packet(phone,255,NULL,0);
    nanosleep(&delay,NULL);
    {struct alt111_resync_snapshot s;pcm4_video_snapshot(&s);
     assert(receiver_available() && !s.config_valid && !s.consumer_primed && !s.source_aus);}
    /* Phone sends its codec before the renderer even exists. */
    screen_packet(phone,1,config,sizeof(config));screen_packet(phone,0,idr,sizeof(idr));nanosleep(&delay,NULL);
    server=socket(AF_INET,SOCK_STREAM,0);assert(server>=0);setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
    address.sin_port=htons(PCM4_CFG_PORT);assert(!bind(server,(struct sockaddr *)&address,sizeof(address)));assert(!listen(server,1));
    consumer=accept_with_timeout(server);assert(consumer>=0);
    screen_packet(phone,1,NULL,0);screen_packet(phone,0,NULL,0);
    screen_packet(phone,0,idr,sizeof(idr));verify_au(consumer);
    {unsigned before,after;struct timespec quiet={1,600000000},burst={0,20000000};
     pthread_mutex_lock(&lock);before=keyframe_requests;pthread_mutex_unlock(&lock);
     nanosleep(&quiet,NULL);
     for(i=0;i<20;i++){screen_packet(phone,1,config,sizeof(config));nanosleep(&burst,NULL);}
     pthread_mutex_lock(&lock);after=keyframe_requests;pthread_mutex_unlock(&lock);
     assert(after>before && after-before<=2); /* Identical CONFIG cannot restart the retry epoch. */
     screen_packet(phone,0,idr,sizeof(idr));verify_au(consumer);}
    /* A partial header must not suspend keyframe recovery. Complete that same
     * packet afterwards and verify the original framing/codec still works. */
    {unsigned char header[128]={0};unsigned before,after;struct timespec quiet={2,0};
     header[0]=sizeof(idr);header[4]=0;
     pthread_mutex_lock(&lock);before=keyframe_requests;pthread_mutex_unlock(&lock);
     assert(send(phone,header,8,0)==8);nanosleep(&quiet,NULL);
     pthread_mutex_lock(&lock);after=keyframe_requests;pthread_mutex_unlock(&lock);
     assert(after>before && after-before<=2);
     assert(send(phone,header+8,120,0)==120);
     assert(!transfer(phone,(void *)idr,sizeof(idr),1));verify_au(consumer);}
    /* A partial encrypted body must likewise retain framing and resync. */
    {unsigned char header[128]={0};unsigned before,after;struct timespec quiet={2,0};
     header[0]=sizeof(idr);header[4]=0;
     pthread_mutex_lock(&lock);before=keyframe_requests;pthread_mutex_unlock(&lock);
     assert(!transfer(phone,header,sizeof(header),1));assert(send(phone,idr,2,0)==2);
     nanosleep(&quiet,NULL);
     pthread_mutex_lock(&lock);after=keyframe_requests;pthread_mutex_unlock(&lock);
     assert(after>before && after-before<=2);
     assert(!transfer(phone,(void *)(idr+2),sizeof(idr)-2,1));verify_au(consumer);}
    puts("PASS: partial phone header/body preserve framing while bounded keyframe resync continues");
    /* Stalled cluster: a nudge after three idle-watchdog arms with no gap over
     * 4 s; busy asks again at the next arm; refused stops asking for good. */
    {struct alt111_resync_snapshot snap;struct source_watch w;memset(&snap,0,sizeof(snap));memset(&w,0,sizeof(w));
     w.snapshot=&snap;nudge_calls=0;nudge_result=0;
     stall_note(&w,1000);stall_note(&w,2800);assert(!nudge_calls);
     stall_note(&w,4600);assert(nudge_calls==1);
     stall_note(&w,6400);stall_note(&w,8200);assert(nudge_calls==1);
     stall_note(&w,13000);stall_note(&w,14800);assert(nudge_calls==1); /* gap: count restarts */
     nudge_result=1;stall_note(&w,16600);assert(nudge_calls==2);
     stall_note(&w,18400);assert(nudge_calls==3);
     nudge_result=-1;stall_note(&w,20200);assert(nudge_calls==4);
     stall_note(&w,22000);stall_note(&w,23800);stall_note(&w,25600);stall_note(&w,27400);assert(nudge_calls==4);}
    puts("PASS: stalled-cluster nudge after three idle arms, busy retry, refusal is final");
    /* A renderer assembly timeout closes with FIN while no new phone AU is
     * queued. The output worker must reconnect without requiring another send. */
    {unsigned before,after;
     pthread_mutex_lock(&lock);before=keyframe_requests;pthread_mutex_unlock(&lock);
     close(consumer);consumer=accept_with_timeout(server);assert(consumer>=0);
     for(i=0;i<10;i++) {
         pthread_mutex_lock(&lock);after=keyframe_requests;pthread_mutex_unlock(&lock);
         if(after>before)break;nanosleep(&delay,NULL);
     }
     assert(after>before);
     screen_packet(phone,0,idr,sizeof(idr));verify_au(consumer);}
    puts("PASS: quiet output detects renderer FIN and reconnects/requests IDR without another phone AU");
    /* Drop/restart only the renderer. The same phone connection and AES
     * generation survive, config is replayed and another IDR is requested. */
    assert(!setsockopt(consumer,SOL_SOCKET,SO_LINGER,&reset,sizeof(reset)));close(consumer);
    for(i=0;i<4;i++){screen_packet(phone,0,idr,sizeof(idr));nanosleep(&delay,NULL);}
    consumer=accept_with_timeout(server);assert(consumer>=0);
    screen_packet(phone,0,idr,sizeof(idr));verify_au(consumer);
    pthread_mutex_lock(&lock);assert(keyframe_requests>=2);pthread_mutex_unlock(&lock);
    {size_t n=768u*1024u;unsigned char *large=malloc(n+4);uint64_t target,until;
     struct alt111_resync_snapshot state;assert(large);memset(large,0x55,n+4);
     large[0]=(unsigned char)(n>>24);large[1]=(unsigned char)(n>>16);large[2]=(unsigned char)(n>>8);large[3]=(unsigned char)n;large[4]=0x65;
     pcm4_video_snapshot(&state);target=state.source_aus+16;
     /* Consumer intentionally stops reading: phone intake must still finish. */
     for(i=0;i<16;i++)screen_packet(phone,0,large,n+4);
     until=now_ms()+3000;do{pcm4_video_snapshot(&state);if(state.source_aus>=target)break;nanosleep(&delay,NULL);}while(now_ms()<until);
     assert(state.source_aus>=target);free(large);}
    close(consumer);close(server);close(phone);
    puts("PASS: Audi queued Annex-B output, IDR priming/reconnect, and12MiB phone intake while renderer stops reading");
}
/* Wireless paired stream-111 bridge double: XOR "cipher" plus a 16-byte tag
 * of 0x5a, so the hook must hand over the header and shrink the body. */
static unsigned bridge_claims,bridge_releases,bridge_opens,bridge_live;
static uint64_t bridge_id;static int bridge_claim_error;static void *bridge_session;
static int fake_claim(void *session,uint64_t id,void **out)
{bridge_claims++;bridge_id=id;bridge_session=session;*out=NULL;if(bridge_claim_error)return bridge_claim_error;
 *out=malloc(1);assert(*out);bridge_live++;return 0;}
static int fake_open(void *ctx,const unsigned char *header,unsigned char *body,uint32_t *length)
{
    uint32_t wire,i;assert(ctx && header && body && length && header[4]==0);
    wire=(uint32_t)header[0]|(uint32_t)header[1]<<8|(uint32_t)header[2]<<16|(uint32_t)header[3]<<24;
    assert(wire==*length);if(*length<=16)return -6705;
    for(i=*length-16;i<*length;i++)if(body[i]!=0x5a)return -6754;
    *length-=16;for(i=0;i<*length;i++)body[i]^=0x33;bridge_opens++;return 0;
}
static void fake_release(void *ctx){assert(ctx && bridge_live);bridge_live--;bridge_releases++;free(ctx);}
static void paired_frame(int fd,const unsigned char *plain,size_t n,unsigned char tag)
{
    unsigned char sealed[64];size_t i;assert(n+16<=sizeof(sealed));
    for(i=0;i<n;i++)sealed[i]=plain[i]^0x33;memset(sealed+n,tag,16);screen_packet(fd,0,sealed,n+16);
}
static void await_source_aus(unsigned target)
{
    uint64_t until=now_ms()+3000;struct timespec delay={0,1000000};struct alt111_resync_snapshot s;
    do{pcm4_video_snapshot(&s);if(s.source_aus>=target)return;nanosleep(&delay,NULL);}while(now_ms()<until);
    assert(!"paired AU deadline");
}
/* The unified library picks its row by the receiver's sha256 only. With
 * PCM4_TEST_AIRPLAY_<CN|US> naming the owner-supplied libairplay.so, each must
 * resolve to its own row; any other file (one byte changed) to none. */
static const struct airplay_profile *airplay_profile_test(const char *variable,const char *label)
{
    const char *path=getenv(variable);const struct airplay_profile *row;
    char altered[]="/tmp/pcm4-airplay-XXXXXX";unsigned char buffer[4096];ssize_t n;int in,out;size_t i,j;
    for(i=0;i<sizeof(airplay_profiles)/sizeof(airplay_profiles[0]);i++)
        for(j=i+1;j<sizeof(airplay_profiles)/sizeof(airplay_profiles[0]);j++)
            assert(strcmp(airplay_profiles[i].sha256,airplay_profiles[j].sha256));
    if(!path || !*path) {
        for(i=0;i<sizeof(airplay_profiles)/sizeof(airplay_profiles[0]);i++)
            if(strstr(airplay_profiles[i].firmware,label))return &airplay_profiles[i];
        assert(0);
    }
    row=find_airplay_profile(path);assert(row && strstr(row->firmware,label));
    in=open(path,O_RDONLY);assert(in>=0);out=mkstemp(altered);assert(out>=0);
    for(i=0;(n=read(in,buffer,sizeof(buffer)))>0;i++) {
        if(!i)buffer[100]^=1;
        assert(write(out,buffer,(size_t)n)==n);
    }
    assert(!close(in) && !close(out));
    assert(!find_airplay_profile(altered));assert(!unlink(altered));
    printf("PASS: %s receiver resolves to its own profile row; one changed byte resolves to none\n",label);
    return row;
}
static unsigned paired_wireless_test(const struct airplay_profile *row)
{
    unsigned stock_before=stock_calls;
    bridge_claims=bridge_releases=bridge_opens=bridge_live=0;bridge_id=0;bridge_session=NULL;
    static const unsigned char config[]={1,66,0,30,255,225,0,2,0x67,0,1,0,2,0x68,0};
    static const unsigned char idr[]={0,0,0,2,0x65,0xaa};
    Mutable session=dict(),other=dict(),plain=dict(),request=dict(),requested=array(),descriptor=dict();
    unsigned char key[16]={9},iv[16]={0};CF response;Boolean done=0;int phone;struct sockaddr_in6 address;
    unsigned before=commands;
    paired_mode=1;bridge_claim=fake_claim;bridge_open=fake_open;bridge_release=fake_release;
    put_int(descriptor,"type",111);put_int(descriptor,"streamConnectionID",789);
    cf.append(requested,descriptor);put(request,"streams",requested);
    /* Stock SetSecurityInfo neither carries a key nor resets a paired session. */
    assert(!security_hook(session,key,iv) && !key_valid && !key_session);
    assert(!setup_hook(session,plain,&response) && key_session==session && !worker_started);cf.release(response);
    assert(!security_hook(session,key,iv) && key_session==session && !key_valid);
    assert(!start_hook(session,NULL) && session_started);
    /* A refused claim advertises capabilities but never opens a listener. */
    bridge_claim_error=-6709;
    assert(!setup_hook(session,request,&response) && !worker_started && !bridge_live);
    assert(count(get(response,"enabledFeatures"))==2 && !streams(response));cf.release(response);
    bridge_claim_error=0;
    assert(!setup_hook(session,request,&response) && worker_started && bridge_id==789 && bridge_session==session);
    assert(bridge_live==1 && !cipher.initialized && commands==before+1);
    assert(integer(cf.at(streams(response),0),"dataPort",NULL)>0);cf.release(response);
    memset(&address,0,sizeof(address));address.sin6_family=AF_INET6;
    address.sin6_addr=in6addr_loopback;address.sin6_port=htons(phone_port());
    phone=socket(AF_INET6,SOCK_STREAM,0);assert(phone>=0);
    assert(!connect(phone,(struct sockaddr *)&address,sizeof(address)));await_receiver(1);
    {struct alt111_resync_snapshot s;unsigned base;pcm4_video_snapshot(&s);base=(unsigned)s.source_aus;
     screen_packet(phone,1,config,sizeof(config)); /* avcC CONFIG stays clear text. */
     paired_frame(phone,idr,sizeof(idr),0x5a);await_source_aus(base+1);
     paired_frame(phone,idr,sizeof(idr),0x5a);await_source_aus(base+2);assert(bridge_opens==2);
     /* An authentication failure ends the stream, as Audi's paired receiver does. */
     paired_frame(phone,idr,sizeof(idr),0x00);await_receiver(0);}
    close(phone);assert(bridge_live==1); /* Owned until the hook stops the receiver. */
    teardown_hook(session,request,0,&done);assert(!done && !worker_started && !bridge_live && key_session==session);
    /* Re-SETUP of 111 claims a fresh key; a new session is adopted cleanly. */
    assert(!setup_hook(session,request,&response) && worker_started && bridge_live==1);cf.release(response);
    assert(!setup_hook(other,plain,&response) && key_session==other && !worker_started && !bridge_live && !session_started);
    cf.release(response);
    teardown_hook(session,NULL,0,&done);assert(key_session==other);
    teardown_hook(other,NULL,0,&done);assert(done && !key_session && !worker_started);
    assert(bridge_claims==3 && bridge_releases==2 && !bridge_live);
    /* The server may drop its reference first: the hook then holds the last
     * one, and releasing it before stock would finalize the session (stock's
     * finalizer re-enters TearDown) under stock's own full teardown. */
    {Mutable last=dict();
     assert(!setup_hook(last,plain,&response) && key_session==last);cf.release(response);
     teardown_session_check=last;teardown_session_refs=0;cf.release(last);
     teardown_hook(last,NULL,0,&done);
     assert(teardown_session_refs==1 && !key_session);teardown_session_check=NULL;}
    paired_mode=0;bridge_claim=NULL;bridge_open=NULL;bridge_release=NULL;
    cf.release(descriptor);cf.release(requested);cf.release(request);cf.release(plain);cf.release(other);cf.release(session);
    stock_before=stock_calls-stock_before;
    printf("PASS: paired wireless 111 (%s): session adoption without legacy key, refused/one-shot claims, clear CONFIG, AEAD frames shrink by tag, auth failure ends stream, context freed on stop\n",row->firmware);
    return stock_before;
}
static void save_setting(const char *root,const char *name,const char *value)
{
    char path[256];int fd;size_t n=strlen(value);
    assert(snprintf(path,sizeof(path),"%s/%s",root,name)<(int)sizeof(path));
    fd=open(path,O_WRONLY|O_CREAT|O_TRUNC,0600);assert(fd>=0);
    assert(write(fd,value,n)==(ssize_t)n);assert(!close(fd));
}
static void cluster_input_test(Mutable stock)
{
    char root[]="/tmp/pcm4-input-test-XXXXXX",path[256];
    Mutable devices=array(),knob=dict();CF response,alt,clone;Status error=0;
    unsigned baseline,allocations,i,before=stock_calls;int fd=mkstemp(root);assert(fd>=0);
    close(fd);assert(!unlink(root));assert(!mkdir(root,0700));
    assert(!setenv("PCM4_TEST_CLUSTER_CONFIG",root,1));
    save_setting(root,"cluster-knob","on\n");
    response=info_hook(NULL,NULL,NULL,&error);alt=cf.at(get(response,"displays"),1);
    assert(integer(alt,"features",NULL)==2 && count(get(response,"hidDevices"))==1);cf.release(response);
    put_text(knob,"name","Eso_Knob");put_text(knob,"uuid","stock-knob");
    put_text(knob,"displayUUID","stock");put_text(knob,"hidDescriptor","opaque-stock-descriptor");
    cf.append(devices,knob);put(stock,"hidDevices",devices);
    baseline=live;creation_calls=0;
    response=info_hook(NULL,NULL,NULL,&error);allocations=creation_calls;
    alt=cf.at(get(response,"displays"),1);clone=cf.at(get(response,"hidDevices"),1);
    assert(integer(alt,"features",NULL)==2 && count(get(response,"hidDevices"))==2);
    assert(equal(get(alt,"primaryInputDevice"),get(clone,"uuid")));
    assert(equal(get(alt,"uuid"),get(clone,"displayUUID")));
    {const struct value *data=get(clone,"hidDescriptor");
     assert(data->kind==6 && data->number==sizeof(test_knob_bytes));
     assert(!memcmp(data->text,test_knob_bytes,sizeof(test_knob_bytes)));
     assert(integer(clone,"vendorID",NULL)==0x1a96 && integer(clone,"productID",NULL)==0x2019);}
    assert(get(clone,"hidDescriptor")!=get(knob,"hidDescriptor"));
    assert(cf.at(get(response,"hidDevices"),0)==knob && count(devices)==1);
    assert(!strcmp(((const struct value *)get(knob,"uuid"))->text,"stock-knob"));
    cf.release(response);assert(live==baseline);
    for(i=0;i<allocations;i++){
        creation_calls=0;fail_creation=(int)i;response=info_hook(NULL,NULL,NULL,&error);
        fail_creation=-1;assert(response==stock);cf.release(response);assert(live==baseline);
    }
    /* Repeated /info calls clone once per response; never grow stock arrays. */
    response=info_hook(NULL,NULL,NULL,&error);assert(count(get(response,"hidDevices"))==2);cf.release(response);
    save_setting(root,"cluster-knob","off\n");
    response=info_hook(NULL,NULL,NULL,&error);alt=cf.at(get(response,"displays"),1);
    assert(integer(alt,"features",NULL)==0 && !get(alt,"primaryInputDevice"));
    assert(count(get(response,"hidDevices"))==1);cf.release(response);
    save_setting(root,"cluster-knob","on\n");
    put_text(knob,"uuid","5a924e64-639d-4ac3-bf30-50434d340061");
    response=info_hook(NULL,NULL,NULL,&error);alt=cf.at(get(response,"displays"),1);
    assert(integer(alt,"features",NULL)==0 && !get(alt,"primaryInputDevice"));cf.release(response);
    put_text(knob,"uuid","stock-knob");
    save_setting(root,"cluster-knob","on\n");cf.append(devices,knob);
    response=info_hook(NULL,NULL,NULL,&error);alt=cf.at(get(response,"displays"),1);
    assert(integer(alt,"features",NULL)==2 && count(get(response,"hidDevices"))==3);cf.release(response);
    /* Generator failures, including allocated output on error, remain passive. */
    for(knob_failure=1;knob_failure<=4;knob_failure++){
        response=info_hook(NULL,NULL,NULL,&error);alt=cf.at(get(response,"displays"),1);
        assert(integer(alt,"features",NULL)==0 && !get(alt,"primaryInputDevice"));cf.release(response);
    }
    knob_failure=0;
    knob_descriptor=NULL;
    response=info_hook(NULL,NULL,NULL,&error);alt=cf.at(get(response,"displays"),1);
    assert(integer(alt,"features",NULL)==0 && !get(alt,"primaryInputDevice"));cf.release(response);
    knob_descriptor=knob_new;
    {CF key=str("hidDevices");cf.remove(stock,key);cf.release(key);}
    cf.release(devices);cf.release(knob);
    snprintf(path,sizeof(path),"%s/cluster-knob",root);assert(!unlink(path));assert(!rmdir(root));
    assert(!unsetenv("PCM4_TEST_CLUSTER_CONFIG"));
    input_info_cases+=stock_calls-before;
    puts("PASS: actual hook knob advertisement, independent binary descriptor, repeated info, generator failure fallback and every allocation failure");
}
/* Cluster map zoom: region refusal, the command sent and the HMI record reader. */
static unsigned zoom_commands;static int64_t zoom_direction_sent=-1;static char zoom_uuid_sent[64];
static Status zoom_command_stub(void *s,CF request,void (*callback)(Status,CF,void *),void *opaque)
{
    const struct value *type=raw_lookup(request,"type"),*params=raw_lookup(request,"params"),*id,*dir;
    assert(s==(void *)9 && callback==zoom_completion && !opaque && type && params);
    assert(type->kind==1 && !strcmp(type->text,"changeMapZoomLevel"));
    id=raw_lookup(params,"uuid");dir=raw_lookup(params,"zoomDirection");assert(id && dir);
    snprintf(zoom_uuid_sent,sizeof(zoom_uuid_sent),"%s",id->text);zoom_direction_sent=dir->number;
    zoom_commands++;return 0;
}
static void cluster_zoom_test(void)
{
    struct pcm4_command_ops ops;char buffer[PCM4_ZOOM_RECORD_MAX+1],dir[]="/tmp/pcm4-zoom-test.XXXXXX",path[96];
    Status (*saved)(void *,CF,void (*)(Status,CF,void *),void *)=send_command;
    unsigned before=live;int fd;size_t i;
    /* Region refusal: only the reviewed CN and US receivers, and only with
     * AirPlayReceiverSessionSendCommand bound. */
    for(i=0;i<sizeof(airplay_profiles)/sizeof(airplay_profiles[0]);i++) {
        int expected=!strncmp(airplay_profiles[i].firmware,"CN ",3) || !strncmp(airplay_profiles[i].firmware,"US ",3);
        assert(zoom_supported(airplay_profiles[i].sha256,1)==expected);
        assert(!zoom_supported(airplay_profiles[i].sha256,0));
    }
    assert(!zoom_supported(NULL,1) && !zoom_supported("0000",1));
    memset(&ops,0,sizeof(ops));send_command=NULL;
    zoom_configure(&ops,airplay_profiles[0].sha256,airplay_profiles[0].firmware);assert(!ops.zoom && !ops.zoom_read);
    send_command=zoom_command_stub;
    zoom_configure(&ops,airplay_profiles[1].sha256,airplay_profiles[1].firmware);assert(!ops.zoom && !ops.zoom_read);
    zoom_configure(&ops,airplay_profiles[2].sha256,airplay_profiles[2].firmware);
    assert(ops.zoom==dispatch_zoom && ops.zoom_read==zoom_read && !ops.zoom_invert);
    /* The command: changeMapZoomLevel{uuid: cluster display, zoomDirection: 0|1}. */
    assert(!dispatch_zoom((void *)9,1) && zoom_commands==1 && zoom_direction_sent==1 && !strcmp(zoom_uuid_sent,uuid));
    assert(!dispatch_zoom((void *)9,0) && zoom_commands==2 && zoom_direction_sent==0);
    assert(live==before);send_command=saved;
    /* Reader: absent 0, a record its bytes, a directory or oversize -1. */
    assert(!unsetenv("PCM4_TEST_ZOOM_PATH") && zoom_read(buffer,sizeof(buffer))==0);
    assert(mkdtemp(dir));snprintf(path,sizeof(path),"%s/rec",dir);
    assert(!setenv("PCM4_TEST_ZOOM_PATH",path,1) && zoom_read(buffer,sizeof(buffer))==0);
    fd=open(path,O_WRONLY|O_CREAT|O_TRUNC,0600);assert(fd>=0);
    assert(write(fd,"PCM4ZOOM1\n1 1 1 1\nEND1\n",23)==23);close(fd);
    assert(zoom_read(buffer,sizeof(buffer))==23 && !memcmp(buffer,"PCM4ZOOM1\n",10));
    fd=open(path,O_WRONLY|O_APPEND);assert(fd>=0);
    for(i=0;i<10;i++)assert(write(fd,"0123456789",10)==10);close(fd);
    assert(zoom_read(buffer,sizeof(buffer))==-1);
    assert(!setenv("PCM4_TEST_ZOOM_PATH",dir,1) && zoom_read(buffer,sizeof(buffer))==-1);
    assert(!unlink(path) && !rmdir(dir) && !unsetenv("PCM4_TEST_ZOOM_PATH"));
    puts("PASS: cluster zoom region refusal (CN/US only, SendCommand required), changeMapZoomLevel command and bounded record reader");
}
/* CN cores 0.6.2-0.6.5: dio_manager's tearDownTheSession and the HTTP
 * connection close fully tore down one session at once. Stock reads
 * session->clock, finalizes it (join + free) and clears the field only
 * afterwards, so both freed one AirTunes clock. The probe models that window;
 * without the per-session gate ASan reports the double free. */
static pthread_mutex_t race_lock=PTHREAD_MUTEX_INITIALIZER;
static void *race_session,*race_clock;
static int race_inside,race_max,race_finished,race_reenter,race_partial_seen;
static void race_probe(void *s,CF request)
{
    void *clock;
    if(s!=race_session)return;
    if(request && raw_lookup(request,"streams")){pthread_mutex_lock(&race_lock);race_partial_seen++;pthread_mutex_unlock(&race_lock);return;}
    if(race_reenter){race_reenter=0;teardown_hook(s,NULL,0,NULL);} /* Finalizer on this thread. */
    pthread_mutex_lock(&race_lock);clock=race_clock;
    if(++race_inside>race_max)race_max=race_inside;pthread_mutex_unlock(&race_lock);
    {struct timespec delay={0,60000000};nanosleep(&delay,NULL);} /* AirTunesClock_Finalize joins. */
    free(clock);
    pthread_mutex_lock(&race_lock);race_clock=NULL;race_inside--;race_finished++;pthread_mutex_unlock(&race_lock);
}
struct race_call{CF request;Boolean done;int finished_before_return;};
static void *race_thread(void *opaque)
{
    struct race_call *call=opaque;
    teardown_hook(race_session,call->request,0,&call->done);
    pthread_mutex_lock(&race_lock);call->finished_before_return=race_finished;pthread_mutex_unlock(&race_lock);
    return NULL;
}
static void concurrent_teardown_test(void)
{
    Mutable session=dict(),partial=dict(),streams=array(),stream=dict(),empty=dict();
    struct race_call calls[3];pthread_t threads[3];unsigned before=teardown_calls;int i;
    put_int(stream,"type",110);cf.append(streams,stream);put(partial,"streams",streams);
    race_session=session;teardown_probe=race_probe;
    /* 1: HTTP close and dio_manager both tear the session down fully (one with an
     * empty request, which stock also treats as full). One stock pass runs; the
     * other waits for it, then returns done without calling stock. */
    race_clock=malloc(32);race_max=race_finished=0;
    memset(calls,0,sizeof(calls));calls[1].request=empty;
    for(i=0;i<2;i++){assert(!pthread_create(&threads[i],NULL,race_thread,&calls[i]));
        if(!i){struct timespec d={0,10000000};nanosleep(&d,NULL);}}
    for(i=0;i<2;i++)assert(!pthread_join(threads[i],NULL));
    assert(race_max==1 && race_finished==1 && teardown_calls==before+1);
    assert(calls[0].done && calls[1].done && calls[1].finished_before_return==1);
    /* 2: a stream teardown arriving during a full one is covered by it. */
    race_clock=malloc(32);race_finished=race_partial_seen=0;memset(calls,0,sizeof(calls));calls[1].request=partial;
    for(i=0;i<2;i++){assert(!pthread_create(&threads[i],NULL,race_thread,&calls[i]));
        if(!i){struct timespec d={0,10000000};nanosleep(&d,NULL);}}
    for(i=0;i<2;i++)assert(!pthread_join(threads[i],NULL));
    assert(race_finished==1 && !race_partial_seen && calls[1].finished_before_return==1 && !calls[1].done);
    /* 3: a full teardown waits for a running stream teardown, then runs. */
    race_clock=malloc(32);race_finished=0;
    {Boolean done=0;teardown_hook(session,partial,0,&done);assert(race_partial_seen==1);}
    teardown_hook(session,NULL,0,NULL);assert(race_finished==1);
    /* 4: re-entry on the tearing thread (stock finalizer) passes through and the
     * slot is released: a later teardown runs stock again. */
    race_clock=malloc(32);race_finished=0;race_reenter=1;before=teardown_calls;
    teardown_hook(session,NULL,0,NULL);
    assert(race_finished==2 && teardown_calls==before+2);
    teardown_hook(session,NULL,0,NULL);assert(race_finished==3 && teardown_calls==before+3);
    for(i=0;i<PCM4_TEARDOWN_SLOTS;i++)assert(!teardown_slots[i].session);
    teardown_probe=NULL;race_session=NULL;
    cf.release(empty);cf.release(stream);cf.release(streams);cf.release(partial);cf.release(session);
    puts("PASS: concurrent full teardowns of one session run stock once (no AirTunes clock double free); stream teardown covered or serialized; same-thread re-entry passes");
}
int main(void)
{
    Mutable display,displays,result,feature_values,descriptor,request,requested;
    signal(SIGPIPE,SIG_IGN); /* Test phone sockets also exercise reset peers. */
    CF response,selected;Status error=0;int okay;unsigned info_allocations,setup_allocations,allocation_cases=0,teardown_cases=0,paired_calls;
    {
        uintptr_t image=0x78000000u,offset=0x23860u;void *expected=(void *)(image+offset);
        lookup_next=NULL;lookup_module=expected;lookup_global=(void *)(image+0x1234);
        assert(resolve_hook((void *)123,"AirPlayReceiverSessionTearDown",image,offset,4)==expected);
        lookup_next=expected;lookup_module=NULL;lookup_global=NULL;
        assert(resolve_hook((void *)123,"AirPlayReceiverSessionTearDown",image,offset,4)==expected);
        lookup_next=(void *)(image+0x1234);lookup_module=(void *)(image+0x5678);lookup_global=(void *)(image+0x7777);
        assert(!resolve_hook((void *)123,"AirPlayReceiverSessionTearDown",image,offset,4));
        lookup_next=NULL;lookup_module=NULL;lookup_global=NULL;
        assert(!resolve_hook((void *)123,"AirPlayReceiverSessionTearDown",image,offset,4));
        puts("PASS: actual hook resolver: global collision, NEXT match, wrong-image candidates and missing teardown retain exact target guard");
    }
    cf.string=text_new;cf.data=data_new;knob_descriptor=knob_new;cf.type=kind;cf.equal=cf_equal;cf.boolean_false=make(5);stock_platform=inbound_stock;stock_control=inbound_stock;cf.dict_type=dictionary_kind;cf.array_type=array_kind;
    cf.dict_count=count;cf.array_count=count;cf.keys=all_keys;cf.get=lookup;cf.at=element;
    cf.retain=retained;cf.release=released;cf.set=set_value;cf.remove=remove_value;
    cf.append=append_value;cf.integer=get_integer;cf.set_integer=set_integer;
    cf.dictionary=new_dictionary;cf.array=new_array;stock_info=info_stock;stock_setup=setup_stock;
    result=dict();display=dict();displays=array();feature_values=array();
    put_text(display,"uuid","stock");put_int(display,"widthPixels",800);put_int(display,"heightPixels",480);
    put_int(display,"widthPhysical",160);put_int(display,"primaryInputDevice",1);
    cf.append(displays,display);put(result,"displays",displays);
    {CF feature=str("stockFeature");cf.append(feature_values,feature);cf.release(feature);}
    put(result,"enabledFeatures",feature_values);stock_response=result;
    enabled=0;response=info_hook(NULL,NULL,NULL,&error);assert(response==result);cf.release(response);
    enabled=1;info_error=-71;response=info_hook(NULL,NULL,NULL,&error);
    assert(response==result && error==info_error);cf.release(response);info_error=0;
    enabled=1;creation_calls=0;response=info_hook(NULL,NULL,NULL,&error);info_allocations=creation_calls;
    assert(response!=result && !error && count(get(response,"displays"))==2);
    selected=element(get(response,"displays"),1);
    assert(integer(selected,"type",&okay)==111 && okay);
    assert(integer(selected,"widthPixels",NULL)==448 && !get(selected,"primaryInputDevice"));
    assert(integer(selected,"widthPhysical",NULL)==110);
    assert(integer(selected,"heightPhysical",NULL)==110);
    {CF view=cf.at(get(selected,"viewAreas"),0),safe=get(view,"safeArea");
     assert(integer(view,"widthPixels",NULL)==448 && integer(view,"heightPixels",NULL)==448);
     assert(integer(safe,"originXPixels",NULL)==104 && integer(safe,"originYPixels",NULL)==44);
     assert(integer(safe,"widthPixels",NULL)==240 && integer(safe,"heightPixels",NULL)==360);
     assert(get(view,"drawUIOutsideSafeArea")==cf.boolean_false);
     assert(120*120+180*180<224*224); /* All four corners fit inside the assumed circle. */}
    assert(count(get(selected,"altScreenSuggestUIURLs"))==3);
    assert(kind(get(cf.at(get(selected,"viewAreas"),0),"viewAreaTransitionControl"))==5);
    assert(count(get(response,"enabledFeatures"))==2);
    assert(integer(display,"widthPixels",NULL)==800 && get(display,"primaryInputDevice"));
    cf.release(response);
    cluster_input_test(result);
    {unsigned i,baseline=live;
     for(i=0;i<info_allocations;i++) {
         fail_creation=(int)i;creation_calls=0;response=info_hook(NULL,NULL,NULL,&error);
         fail_creation=-1;assert(response==result);cf.release(response);assert(live==baseline);allocation_cases++;
     }}
    /* The selected URL applies both at /info and at live showUI; malformed
     * or missing settings safely use the existing combined default. */
    {char root[]="/tmp/pcm4-view-test-XXXXXX",path[256],expected[192],actual[192];
     const char *scenes[]={"map-card\n","map-only\n","card-only\n"};
     const char *states[]={"invalid\n","on\n","off\n"};
     const char *placements[]={"auto\n","left\n","top\n","right\n"};
     const char *alignments[]={"","leftAligned","topAligned","rightAligned"};
     unsigned scene,speed,eta,placement,profile;int fd=mkstemp(root);assert(fd>=0);
     close(fd);assert(!unlink(root));assert(!mkdir(root,0700));
     assert(!setenv("PCM4_TEST_CLUSTER_CONFIG",root,1));
     assert(configured_layout()==PCM4_CLUSTER_MAP_CARD);
     for(scene=0;scene<3;scene++)for(speed=0;speed<3;speed++)
     for(eta=0;eta<3;eta++)for(placement=0;placement<4;placement++) {
         save_setting(root,"cluster-view",scenes[scene]);
         save_setting(root,"speed-limit",states[speed]);
         save_setting(root,"arrival-info",states[eta]);
         save_setting(root,"turn-card-placement",placements[placement]);
         profile=scene|(speed<<2)|(eta<<4)|(placement<<6);
         assert(configured_layout()==profile);
         snprintf(expected,sizeof(expected),"%s%s%s%s%s%s%s",layout_url(scene),
             speed?"?showSpeedLimit=":"",speed?(speed==1?"yes":"no"):"",
             eta?(speed?"&showETA=":"?showETA="):"",eta?(eta==1?"yes":"no"):"",
             placement?(speed||eta?"&maneuverLayout=":"?maneuverLayout="):"",alignments[placement]);
         profile_url(profile,actual,sizeof(actual));assert(!strcmp(expected,actual));
         response=info_hook(NULL,NULL,NULL,&error);profile_info_cases++;
         selected=element(get(response,"displays"),1);
         assert(!strcmp(((const struct value *)get(selected,"initialURL"))->text,expected));
         cf.release(response);
         stock_start=start_stock;send_command=command_stock;
         assert(!dispatch_projection((void *)1,1,ALT111_CMD_SHOW,0,profile));
         assert(!strcmp(last_command_url,expected));
     }
     save_setting(root,"cluster-view","invalid\n");save_setting(root,"speed-limit","on\ntrailing");
     save_setting(root,"arrival-info","ON\n");save_setting(root,"turn-card-placement","rightAligned\n");
     assert(configured_layout()==PCM4_CLUSTER_MAP_CARD);
     for(scene=0;scene<4;scene++) {
         const char *names[]={"cluster-view","speed-limit","arrival-info","turn-card-placement"};
         snprintf(path,sizeof(path),"%s/%s",root,names[scene]);assert(!unlink(path));
     }
     assert(!rmdir(root));assert(!unsetenv("PCM4_TEST_CLUSTER_CONFIG"));
     commands=0;puts("PASS: persisted cluster URL, 108 initial/live scene-speed-ETA-placement profiles, missing/invalid defaults");}
    /* Repeated /info must not accumulate auxiliary displays or alter stock. */
    response=info_hook(NULL,NULL,NULL,&error);assert(count(get(response,"displays"))==2);cf.release(response);
    request=dict();test_disabled=1;
    assert(!setup_hook((void *)1,request,&response) && response==result);cf.release(response);
    test_disabled=0;assert(!setup_hook((void *)1,request,&response));
    assert(response!=result && count(get(response,"enabledFeatures"))==2);
    assert(count(get(result,"enabledFeatures"))==1 && !worker_started);cf.release(response);cf.release(request);
    request=dict();requested=array();descriptor=dict();put_int(descriptor,"type",111);
    put_int(descriptor,"streamConnectionID",123);cf.append(requested,descriptor);put(request,"streams",requested);
    assert(find_stream(request,111,&selected)==1 && selected==descriptor);
    setup_error=-72;assert(setup_hook((void *)1,request,&response)==setup_error);
    assert(response==result && !worker_started);cf.release(response);setup_error=0;
    assert(!setup_hook((void *)1,request,&response)); /* Capabilities still advertised without a captured matching key. */
    assert(response!=result && !worker_started && count(get(response,"enabledFeatures"))==2);cf.release(response);
    cf.append(requested,descriptor);assert(find_stream(request,111,NULL)==2);
    assert(!setup_hook((void *)1,request,&response) && response!=result && count(get(response,"enabledFeatures"))==2);cf.release(response);
    /* Successful key/session association and real listener allocation. */
    cf.release(request);cf.release(requested);
    request=dict();requested=array();cf.append(requested,descriptor);put(request,"streams",requested);
    {Mutable session=dict();unsigned char key[16]={1},iv[16]={0};Boolean done=0;
     stock_security=security_stock;stock_teardown=teardown_stock;stock_start=start_stock;send_command=command_stock;
     crypto_api.derive=derive_stub;crypto_api.init=cipher_init;crypto_api.update=cipher_update;crypto_api.final=cipher_final;
     security_error=-73;assert(security_hook(session,key,iv)==security_error);
     assert(!key_valid && !key_session && !worker_started);security_error=0;
     assert(!security_hook(session,key,iv));assert(key_valid && key_session==session);
     assert(!setup_hook((void *)2,request,&response) && response!=result && count(get(response,"enabledFeatures"))==2);cf.release(response);
     start_error=-74;assert(start_hook(session,NULL)==start_error && !session_started && !commands);start_error=0;
     assert(!start_hook(session,NULL) && session_started && !commands);
     creation_calls=0;assert(!setup_hook(session,request,&response));setup_allocations=creation_calls;assert(commands==1);
     assert(response!=result && worker_started && streams(response));
     assert(fcntl(listener,F_GETFL,0)&O_NONBLOCK);
     selected=cf.at(streams(response),0);assert(integer(selected,"dataPort",NULL)>0);
     assert(integer(selected,"streamID",NULL)==111);cf.release(response);
     {CF suggestion=str("suggestUI"),modes=str("modesChanged");Mutable main_req=dict(),main_list=array(),main_desc=dict(),empty=dict();
      assert(!platform_hook(session,0,suggestion,NULL,NULL,NULL));
      assert(platform_hook((void *)2,0,suggestion,NULL,NULL,NULL)==-6714);
      assert(control_hook(session,0,modes,NULL,NULL,NULL)==-6714);
      put_int(main_desc,"type",110);cf.append(main_list,main_desc);put(main_req,"streams",main_list);
      teardown_hook(session,main_req,0,&done);assert(worker_started && key_valid && key_session==session);
      teardown_hook(session,empty,0,&done);assert(worker_started && key_valid);
      cf.release(suggestion);cf.release(modes);cf.release(main_req);cf.release(main_list);cf.release(main_desc);cf.release(empty);}
     receiver_network_test();receiver_reconnect_test();
     teardown_hook(session,request,0,&done);assert(!done && key_valid && !worker_started && key_session==session);
     assert(!setup_hook(session,request,&response));cf.release(response);assert(worker_started && commands==2);
     {unsigned iteration,baseline_fds=0,baseline_cf=0;
      for(iteration=0;iteration<100;iteration++) {
          teardown_hook(session,request,0,&done);assert(!done && !worker_started && key_valid);
          if(!iteration){baseline_fds=open_test_descriptors();baseline_cf=live;}
          assert(open_test_descriptors()==baseline_fds && live==baseline_cf);
          assert(!setup_hook(session,request,&response) && worker_started);cf.release(response);
      }
      assert(commands==102);}
     {unsigned i,baseline=live;
      for(i=0;i<setup_allocations;i++) {
          fail_creation=(int)i;creation_calls=0;assert(!setup_hook(session,request,&response));
          fail_creation=-1;cf.release(response);teardown_hook(session,request,0,&done);
          assert(!worker_started && key_valid && live==baseline);allocation_cases++;
      }}
     {Mutable mixed=dict(),list=array(),other=dict();unsigned i,n,baseline;
      put_int(other,"type",96);cf.append(list,descriptor);cf.append(list,other);put(mixed,"streams",list);
      creation_calls=0;teardown_hook(session,mixed,0,&done);n=creation_calls;
      assert(done && !teardown_aux && key_valid);baseline=live;
      for(i=0;i<n;i++) {
          assert(!setup_hook(session,request,&response));cf.release(response);
          fail_creation=(int)i;creation_calls=0;teardown_hook(session,mixed,0,&done);fail_creation=-1;
          teardown_hook(session,request,0,&done); /* Retry clears private state after an early lookup failure. */
          assert(!worker_started && key_valid && live==baseline);teardown_cases++;
      }
      cf.release(mixed);cf.release(list);cf.release(other);}
     /* The old hook performed a sixth temporary-key allocation immediately
      * before array_count(). Failure there passed NULL to the stock CF API. */
     assert(!setup_hook(session,request,&response));cf.release(response);
     fail_creation=5;creation_calls=0;teardown_hook(session,request,0,&done);fail_creation=-1;
     assert(!done && !worker_started && key_valid);
     {unsigned before=commands;
      assert(!actual_setup_hook(session,request,&response));cf.release(response);
      assert(queued_session==session);
      teardown_hook(session,request,0,&done);drain_command();
      assert(!queued_session && commands==before && key_valid);}
     teardown_hook(session,NULL,0,&done);assert(done && !key_valid && !worker_started && !key_session);
     /* Replug with a different session, key and connection ID. An old
      * session's delayed full teardown must not tear down this receiver. */
     {Mutable next=dict();int phone;struct sockaddr_in6 address;
      key[0]=2;expected_connection_id=456;put_int(descriptor,"streamConnectionID",456);
      assert(!security_hook(next,key,iv));assert(key_valid && key_session==next && !session_started);
      assert(!setup_hook(next,request,&response));cf.release(response);
      assert(worker_started && derived_master==2 && cipher.initialized);
      assert(!start_hook(next,NULL) && session_started);
      teardown_hook(session,NULL,0,&done);
      assert(worker_started && key_session==next && key_valid && cipher.initialized);
      memset(&address,0,sizeof(address));address.sin6_family=AF_INET6;
      address.sin6_addr=in6addr_loopback;address.sin6_port=htons(phone_port());
      phone=socket(AF_INET6,SOCK_STREAM,0);assert(phone>=0);
      assert(!connect(phone,(struct sockaddr *)&address,sizeof(address)));await_receiver(1);
      close(phone);await_receiver(0);assert(!cipher.initialized && !receiver_available());
      teardown_hook(next,NULL,0,&done);
      assert(!worker_started && !key_session && !key_valid);cf.release(next);}
     cf.release(session);}
    cluster_zoom_test();
    concurrent_teardown_test();
    paired_calls=paired_wireless_test(airplay_profile_test("PCM4_TEST_AIRPLAY_CN","CN K0816"));
    paired_calls+=paired_wireless_test(airplay_profile_test("PCM4_TEST_AIRPLAY_US","US K5186_1"));
    cf.release(request);cf.release(requested);cf.release(descriptor);
    cf.release(cf.boolean_false);cf.release(feature_values);cf.release(displays);cf.release(display);cf.release(result);
    assert(!live);
    assert(stock_calls==115+paired_calls+profile_info_cases+input_info_cases+allocation_cases+teardown_cases);
    puts("PASS: auxiliary descriptor, stock features/ownership preserved, repeated info, missing-key and duplicate-stream delegation");
    puts("PASS: stock info/setup/security/start errors preserved; command reentry outside lifecycle lock; 100 auxiliary setup/teardown cycles with stable descriptors and CF objects");
    printf("PASS: %u individual CF string/dictionary/array creation failures across info/setup; stock result/ownership and cleanup retained\n",allocation_cases);
    printf("PASS: %u teardown creation failures; mixed streams filtered, retry cleanup and retained ownership checked\n",teardown_cases);
    puts("PASS: regression for the old auxiliary-teardown null-array crash");
    puts("PASS: teardown cancels a queued showUI before the deferred dispatcher enters stock");
    return 0;
}
