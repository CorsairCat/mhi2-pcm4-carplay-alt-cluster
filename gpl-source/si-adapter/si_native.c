/* MHI2Q SI native bindings (ABI 3). All native addresses
 * come from the CRC32-verified struct si_cave_header populated on-device.
 * All mutations run on SI's controller thread. */
#include "si_native.h"
#include "si_protocol.h"
#include "si_runtime_guard.h"
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>

#define DP_OFF 264u
#define RECORD_SIZE 208u

struct si_native_layout {
    unsigned record_count, record_array, transport, name;
    unsigned active_app, active_state, active_device, connection_flags;
    unsigned published_list, child_source;
    unsigned handler_event, pending_job;
};

static const struct si_native_layout audi_layout = {
    .record_count = 440, .record_array = 448, .transport = 28, .name = 36,
    .active_app = 1240, .active_state = 1244, .active_device = 1256,
    .connection_flags = 1272, .published_list = DP_OFF + 232,
    .child_source = 0xcd0, .handler_event = 0xf8, .pending_job = 0x30,
};

static const struct si_native_layout pcm4_layout = {
    .record_count = 0x1d0, .record_array = 0x1d8, .transport = 0x18, .name = 32,
    .active_app = 0x488, .active_state = 0x48c, .active_device = 0x498,
    .connection_flags = 0x4a8, .published_list = 0x230,
    .child_source = 0xc50, .handler_event = 0xd8, .pending_job = 0x38,
};

static const struct si_native_layout *layout(void) {
    return si_guard_is_pcm4() ? &pcm4_layout : &audi_layout;
}
static uint32_t get(const void *p, unsigned off) { return *(const uint32_t *)((const char *)p+off); }
static void put(void *p, unsigned off, uint32_t v) { *(uint32_t *)((char *)p+off)=v; }
static void *ptr(uint32_t v) { return (void *)(uintptr_t)v; }
static void *data(void *ctx) { return ptr(((struct si_native_context *)ctx)->controller+DP_OFF); }
static const struct si_cave_header *hdr(void) { return si_guard_header(); }
static void *find(void *dp, uint32_t id) {
    const struct si_native_layout *l = layout();
    uint32_t n=get(dp,l->record_count), array=get(dp,l->record_array);
    if (n>100 || (n && !array)) return NULL;
    for (uint32_t i=0;i<n;++i) {
        void *r=ptr(get(ptr(array),i*4));
        if (r && get(r,0)==id) return r;
    }
    return NULL;
}
static void publish(void *ctx) {
    struct si_native_context *c=ctx;
    const struct si_cave_header *h=hdr();
    if (!h) return;
    ((void (*)(void *,void *,int))(uintptr_t)h->publish)(ptr(c->impl),ptr(c->controller+layout()->published_list),1);
}
static int snapshot(void *ctx, struct si_native_status *s) {
    void *dp=data(ctx);
    const struct si_native_layout *l = layout();
    s->app = (int32_t)get(dp,l->active_app);
    s->state = (int32_t)get(dp,l->active_state);
    s->device = get(dp,l->active_device);
    return 1;
}
static void string_set(void *s, const char *v) {
    const struct si_cave_header *h=hdr();
    if (!h) return;
    /* libutil setString: encoding 3 preserves validated UTF-8. */
    ((void (*)(void *,const char *,int,unsigned,int))(uintptr_t)h->string_set_plt)(s,v,3,0,0);
}
static int receiver_available(void) {
    const char *path=getenv("CARPLAY_DIO_OWNER_LOCK");
    if (!path || !*path)
        path=(access("/ramdisk/var/run", W_OK)==0)
            ? "/ramdisk/var/run/.carplay_dio_owner.lock"
            : "/mnt/persist/.carplay_dio_owner.lock";
    int fd=open(path,O_RDWR);
    if (fd<0) return errno==ENOENT;
    struct flock held; memset(&held,0,sizeof(held));
    held.l_type=F_WRLCK; held.l_whence=SEEK_SET;
    int ok=fcntl(fd,F_GETLK,&held)==0; close(fd);
    return ok && (held.l_type==F_UNLCK ||
        (held.l_pid>1 && (uint32_t)held.l_pid==si_control_owner_pid()));
}
static int upsert(void *ctx, uint32_t *id, const char *key, const char *name) {
    const struct si_cave_header *h=hdr();
    if (!h) return SI_UNAVAILABLE;
    void *dp=data(ctx);
    void *record=*id?find(dp,*id):NULL;
    if (record) {
        if (get(record,layout()->transport)!=2) return SI_NOT_TAKEN;
        string_set((char *)record+layout()->name,name); publish(ctx); return SI_OK;
    }
    union { uint64_t alignment; unsigned char bytes[RECORD_SIZE]; } temporary;
    memset(&temporary,0,sizeof(temporary));
    ((void (*)(void *))(uintptr_t)h->record_ctor)(temporary.bytes);
    void *info=temporary.bytes+8;
    *(uint16_t *)((char *)info+8)=0x05ac;
    const int pcm4 = si_guard_is_pcm4();
    const unsigned name_offset = pcm4 ? 24 : 28;
    const unsigned strings = pcm4 ? 3 : 4;
    char *native_name = (char *)info + name_offset;
    char *native_key = native_name + 40;
    string_set(native_name,name);
    string_set(native_key,key);
    uint32_t native_id;
    if (pcm4) {
        /* The stock caller passes the ID key and mutable display name separately. */
        put(info,0x10,2);
        put(info,0x14,2);
        native_id = ((uint32_t (*)(void *,void *,void *))(uintptr_t)h->upsert)
            (dp,native_key,native_name);
    } else {
        put(info,20,2);
        put(info,24,2);
        put(info,188,0);
        put(info,192,0);
        native_id = ((uint32_t (*)(void *,void *))(uintptr_t)h->upsert)(dp,info);
    }
    if (native_id && (!*id || native_id==*id)) {
        *id=native_id;
        ((void (*)(void *,uint32_t,void *))(uintptr_t)h->upsert_commit)(dp,native_id,info);
    }
    for (unsigned i=0;i<strings;++i)
        ((void (*)(void *))(uintptr_t)h->string_dtor_plt)(native_name+40*i);
    void *stored=native_id && native_id==*id ? find(dp,*id) : NULL;
    if (!stored) return SI_UNAVAILABLE;
    publish(ctx);
    /* Record words before the name field: id, flags, transport (0x18) and
     * the supported-types mask (0x1c, CarPlay=2). No name or address. */
    fprintf(stderr,"[si-publish] device=%u words=%08x %08x %08x %08x %08x %08x %08x %08x\n",
        native_id,get(stored,0),get(stored,4),get(stored,8),get(stored,12),
        get(stored,16),get(stored,20),get(stored,24),get(stored,28));
    return SI_OK;
}
static int remove_phone(void *ctx, uint32_t id) {
    const struct si_cave_header *h=hdr();
    if (!h) return SI_UNAVAILABLE;
    void *dp=data(ctx), *r=find(dp,id);
    if (!r) return SI_OK;
    if (get(r,layout()->transport)!=2 || ((int32_t)get(dp,layout()->active_app)!=-1 && get(dp,layout()->active_device)==id)) return SI_BUSY;
    ((void (*)(void *,uint32_t))(uintptr_t)h->remove_phone)(dp,id);
    publish(ctx); return find(dp,id)?SI_UNAVAILABLE:SI_OK;
}
static int activate(void *ctx, uint32_t id, uint32_t app) {
    const struct si_cave_header *h=hdr();
    if (!h) return SI_UNAVAILABLE;
    struct si_native_context *c=ctx;
    void *dp=data(ctx);
    if (!find(dp,id)) return SI_NOT_FOUND;
    if ((int32_t)get(dp,layout()->active_app)!=-1 && get(dp,layout()->active_device)!=id) return SI_BUSY;
    if (!receiver_available()) return SI_BUSY;
    ((void (*)(void *,uint32_t,uint32_t))(uintptr_t)h->connect_fn)(ptr(c->controller),id,app);
    return get(dp,layout()->active_device)==id && get(dp,layout()->active_app)==app ? SI_OK:SI_NOT_TAKEN;
}
static int cancel(void *ctx, uint32_t id) {
    const struct si_cave_header *h=hdr();
    if (!h) return SI_UNAVAILABLE;
    struct si_native_context *c=ctx; void *dp=data(ctx);
    if ((int32_t)get(dp,layout()->active_app)==-1 || get(dp,layout()->active_device)!=id) return SI_OK;
    void *state=((void *(*)(void *))(uintptr_t)h->get_state)(ptr(c->controller));
    if (!state) return SI_UNAVAILABLE;
    uint32_t vt=get(state,0), fn=get(ptr(vt),32);
    if (!fn) return SI_UNAVAILABLE;
    ((void (*)(void *,uint32_t,int))(uintptr_t)fn)(state,id,1);
    return SI_OK;
}
static int alive(void *ctx, uint32_t pid) {
    (void)ctx; return pid && (kill((int)pid,0)==0 || errno==EPERM);
}
static int child_state(void *ctx,uint32_t kind,uint32_t value,uint32_t cookie) {
    const struct si_cave_header *h=hdr();
    if (!h) return SI_UNAVAILABLE;
    struct si_native_context *c=ctx;
    if(kind>SI_ASI_RESTART)return SI_BAD_REQUEST;
    void *source=ptr(c->controller+layout()->child_source);
    void *event=((void *(*)(void))(uintptr_t)h->ev_ctors[kind])();
    if(!event)return SI_UNAVAILABLE;
    put(event,8,get(source,8));put(event,16,get(source,16));put(event,20,get(source,20));
    if(kind==SI_ASI_STATE)put(event,28,((uint32_t (*)(uint32_t))(uintptr_t)h->enum_conv)(value));
    if(kind==SI_ASI_WATCHDOG){*(uint16_t *)((char *)event+26)=(uint16_t)cookie;put(event,28,value);}
    if(kind==SI_ASI_FLUSH)*((uint8_t *)event+25)=(uint8_t)value;
    ((void (*)(void *))(uintptr_t)get(ptr(get(event,0)),8))(event);
    ((void (*)(void *))(uintptr_t)get(ptr(get(event,0)),4))(event);
    return SI_OK;
}
/* PCM4 SI finishes a cleanup (pending job 2) with event 19, which returns
 * the context to app -1, only once the handler's stopped byte (job word +32)
 * is set. Its own child-stopped callback (0x180078 on MU0815) sets the byte
 * and kicks; reset_jobs clears it. When the receiver was already gone before
 * the cleanup, or its stop notification is lost, SI waits in state 18 for
 * ever. Do what that callback does, only in that exact state. The Audi SI
 * tests the byte the other way round and never stalls here, and so does the
 * US MU1476 SI (si_guard_is_pcm4_mu0815): CN only. */
static void *cleanup_handler;
static int wireless_handler(void *handler, uint32_t *id);
static int release_cleanup(void *ctx) {
    const struct si_cave_header *ch=hdr();
    void *h=cleanup_handler; uint32_t id;
    (void)ctx;
    if (!ch || !h || !si_guard_is_pcm4_mu0815()) return 0;
    const unsigned first=layout()->pending_job;
    if (get(h,first)!=2u) return 0;
    for (unsigned off=first+4;off<=first+20;off+=4) if (get(h,off)!=UINT32_MAX) return 0;
    uint8_t *stopped=(uint8_t *)h+first+32;
    if (*stopped) return 0;
    if (!wireless_handler(h,&id)) return 0;
    void *dp=ptr(get(h,40));
    if (get(dp,layout()->active_app)!=0u || get(dp,layout()->active_state)!=18u) return 0;
    fprintf(stderr,"[si-adapter] state 18 released: receiver gone and SI stop notification missing (device=%u)\n",(unsigned)id);
    *stopped=1;
    ((void (*)(void *,int))(uintptr_t)ch->handler_kick)(h,1);
    return 1;
}
const struct si_native_ops si_native_operations={snapshot,upsert,remove_phone,activate,cancel,alive,child_state,release_cleanup};

int si_native_child_transport(void) {
    const struct si_cave_header *h=hdr();
    if (!h) return -1;
    uint32_t controller=get(ptr(h->controller_ptr),0);
    if (!controller) return -1;
    void *dp=ptr(controller+DP_OFF);
    if (get(dp,layout()->active_app)!=0) return -1;
    uint32_t id=get(dp,layout()->active_device); void *r=find(dp,id);
    if (r && get(r,layout()->transport)==1) return 0;
    if (si_control_wireless(id) || (r && get(r,layout()->transport)==2)) return 1;
    return -1;
}

static int wireless_handler(void *handler, uint32_t *id) {
    void *dp=ptr(get(handler,40)); *id=get(dp,layout()->active_device);
    void *r=find(dp,*id);
    return si_control_wireless(*id) || (r && get(r,layout()->transport)==2);
}
static void event(void *handler, uint32_t state) {
    const struct si_cave_header *h=hdr();
    if (!h) return;
    ((void (*)(void *,uint32_t *))(uintptr_t)h->handler_event)((char *)handler+layout()->handler_event,&state);
}
static void reset_jobs(void *h, uint32_t pending) {
    const unsigned first = layout()->pending_job;
    put(h,first,pending);
    for (unsigned off=first+4;off<first+32;off+=4) put(h,off,UINT32_MAX);
    put(h,first+32,0);
}
int32_t si_native_prepare(void *h, uint32_t retry, uint32_t unused) {
    const struct si_cave_header *ch=hdr();
    (void)unused; uint32_t id;
    if (!ch || !wireless_handler(h,&id)) return 0;
    if (!receiver_available() || !si_control_prepare(id)) { event(h,11); return 1; }
    void *dp=ptr(get(h,40)); put(dp,layout()->connection_flags,0);
    reset_jobs(h,retry?3u:1u);
    if (!retry) event(h,16);
    ((void (*)(void *,int))(uintptr_t)ch->handler_kick)(h,1);
    return 1;
}
/* Handler of the last wireless cleanup; handlers live as long as SI. */
static void *cleanup_handler;
int32_t si_native_cleanup(void *h, uint32_t error, uint32_t port_reset) {
    const struct si_cave_header *ch=hdr();
    (void)error; (void)port_reset; uint32_t id;
    if (!ch || !wireless_handler(h,&id)) return 0;
    cleanup_handler=h;
    reset_jobs(h,2); event(h,18);
    ((void (*)(void *,int))(uintptr_t)ch->handler_kick)(h,1);
    return 1;
}
int32_t si_native_connect(void *controller, uint32_t device, uint32_t app) {
    const struct si_cave_header *h=hdr();
    if (!h) return 0;
    struct si_native_context ctx={(uint32_t)(uintptr_t)controller,get(controller,si_guard_controller_impl_offset())};
    void *dp=data(&ctx), *r=find(dp,device);
    if (r && get(r,layout()->transport)==2) {
        if (app!=0) return 1;
        return si_control_connect_wireless(&ctx, device) ? 0 : 1;
    }
    if (!r || get(r,layout()->transport)!=1 || app>3 ||
        !((int (*)(void *,uint32_t,uint32_t))(uintptr_t)h->chk_app_dev)(dp,app,device) ||
        !((int (*)(void *,uint32_t))(uintptr_t)h->chk_app_ok)(dp,app) ||
        !((int (*)(void *,uint32_t,uint32_t))(uintptr_t)h->chk_dev_app)(dp,device,app)) return 0;
    return si_control_before_connect(&ctx,device,app);
}
int32_t si_native_carplay_device(void *dp, uint32_t app, uint32_t device) {
    const struct si_cave_header *h=hdr();
    if (!h) return 0;
    uint32_t controller=get(ptr(h->controller_ptr),0);
    if (!controller || dp!=ptr(controller+DP_OFF) || app!=0) return 0;
    void *r=find(dp,device);
    return r && get(r,layout()->transport)==2 && si_control_prepare(device);
}
