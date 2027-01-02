/*
 * libpcm4-iap2-rgd.so (r5): cluster turn-by-turn for wired CarPlay.
 *
 * Preloaded into stock mm-ipod by pcm4-mm-ipod. Wired iAP2 is stock
 * ipod-drvr-iap2.so, which has no RouteGuidanceDisplayComponent and an empty
 * message group 0x52. Once that driver is loaded, and only if its size names a
 * known profile and every word below matches it (pcm4_iap2_rgd_core.c), these
 * driver-local slots are patched (plus group 0x4E, see 0.8.2 below):
 *   1. identification entry 23 (parameter 0x18): our wrapper runs the stock
 *      builder, then appends parameter 0x1E (built by the shared wireless
 *      rgd_hook.c); a failed append leaves the stock message unchanged;
 *   2. group 0x52 in iap2_ctrl_msg_table: 5201/5202/5204 (device to accessory),
 *      so the driver accepts them instead of logging "Invalid packet";
 *   3. GOT ipod_cfg_find: [ident] recvmsgs/sendmsgs gain 0x5201,0x5202,0x5204
 *      and 0x5200,0x5203 (iap2.cfg itself is not changed);
 *   4. GOT memcpy: the copy at link_get_transport_data+0x3dc (return
 *      +RGD_DRV_RECV_RET) is the receive tap; every other copy only pays one
 *      compare.
 * Nothing else in the process is replaced: no symbol interposition, no signal
 * handlers. A worker thread decodes 0x52xx with the shared rgd_hook.c and sends
 * EVT_RGD_UPDATE frames to the HMI (ClusterTbt, 127.0.0.1:19810). RouteGuidance
 * start (0x5200) goes out through libiap2client's raw send on our own
 * /dev/ipodN.
 *
 * 0.8.2: loaded at every plug-in while wireless is installed; the HMI's
 * "Turn-by-turn in cluster" switch decides whether the cluster shows the
 * updates (ClusterTbt), so route guidance is always declared and started
 * here. Group 0x4E also gains 0x4E0E DeviceTransportIdentifierNotification
 * (declared in [ident] recvmsgs): its Bluetooth address is written to
 * usb-phone for the wireless daemon, which dials exactly that phone when the
 * wired session ends. The driver is chosen by its size (the boot identity
 * check has matched the firmware's files) and every word touched is checked.
 * IdentificationRejected: with the component appended, route guidance goes
 * off (rgd.rejected; the keeper keeps iap2-rgd.rejected) and 0x4E0E stays;
 * a second rejection with 0x4E0E listed turns that off too (usbid.rejected,
 * kept as iap2-usbid.rejected): the launcher then runs stock mm-ipod.
 *
 * Logs never carry road names, destinations or other phone text.
 */
#include "pcm4_iap2_rgd_core.h"

#include "framework/bus.h"
#include "framework/hook_framework.h"
#include "framework/iap2_protocol.h"
#include "framework/logging.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#ifdef __QNXNTO__
#include <sys/neutrino.h>
#endif

#ifndef RGD_DIR
#define RGD_DIR "/ramdisk/var/run/pcm4-iap2"
#endif
#ifndef RGD_DEV_FMT
#define RGD_DEV_FMT "/dev/ipod%d"
#endif
#define RGD_LOG       RGD_DIR "/rgd.log"
#define RGD_STATE     RGD_DIR "/rgd.state"
#define RGD_REJECTED  RGD_DIR "/rgd.rejected"
#define RGD_USBID_REJECTED RGD_DIR "/usbid.rejected"
#ifndef RGD_USB_PHONE
#ifdef RGD_HOST_TEST
#define RGD_USB_PHONE RGD_DIR "/usb-phone"
#else
#define RGD_USB_PHONE "/ramdisk/var/run/pcm4-wireless/usb-phone"
#endif
#endif
#define RGD_LOG_MAX   (128 * 1024)
#define RING_N        16
#define RING_DATA     8192
#define QUEUE_N       64
#define DRIVER_NAME   "ipod-drvr-iap2.so"
#define STOCK_SUFFIX  "/mm-ipod.stock"

DEFINE_LOG_MODULE(pcm4-rgd);

extern const hook_module_def_t rgd_module_def;

/* ------------------------------------------------------------------------ */
/* State */

typedef int (*builder_fn)(void *ctx, void *pkt);
typedef int (*addparam_fn)(void *ctx, void *pkt, uint16_t id, const void *data, size_t len);
typedef char *(*cfg_find_fn)(void *cfg, const char *section, const char *key);

struct msginfo { const char *name; uint32_t flags; const void *params; };

/* Writable: the driver's IdentificationRejected handler may set flags here. */
static char g_group_name[] = "Route Guidance";
static struct msginfo g_group_msgs[RGD_GROUP_COUNT] = {
    { NULL, 0, NULL },
    { "RouteGuidanceUpdate", 2, NULL },
    { "RouteGuidanceManeuverUpdate", 2, NULL },
    { NULL, 0, NULL },
    { "RouteGuidanceLaneGuidance", 2, NULL },
};
/* 0.8.2: group 0x4E, filled by rgd_apply (stock records + 0x4E0E). */
static char g_transport_name[] = "DeviceTransportIdentifierNotification";
static struct msginfo g_devn_msgs[RGD_DEVN_COUNT];

static const rgd_profile_t *g_prof;
static rgd_plan_t g_plan;
static builder_fn g_orig_builder;
static addparam_fn g_addparam;
static cfg_find_fn g_cfg_real;
static uintptr_t g_recv_ret;
static volatile int g_installed;
static volatile int g_append_on = 1;
static volatile int g_appended_round;
static volatile int g_transport_on = 1;
static volatile int g_transport_round;
static volatile int g_usb_clear;
static unsigned long g_usb_ids, g_usb_bad;
static volatile int g_accepted;
static volatile unsigned g_gen;
static unsigned long g_appends, g_rejects, g_accepts, g_route_msgs, g_starts, g_ring_drop;
static uint16_t g_component;
static char g_recv_buf[160], g_send_buf[160];

static hook_context_t g_ctx;
static rgd_link_t g_link;

/* Tap ring and worker wake-up (one lock). */
static pthread_mutex_t g_q = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
struct ring_entry { unsigned gen; uint16_t id; uint16_t len; uint8_t data[RING_DATA]; };
static struct ring_entry g_ring[RING_N];
static unsigned g_ring_head, g_ring_count;
static int g_ev_accepted, g_ev_rejected;

/* Bus (one lock). */
static pthread_mutex_t g_bus = PTHREAD_MUTEX_INITIALIZER;
struct frame { uint16_t type; uint8_t flags; uint32_t len; uint8_t *data; };
static struct frame g_queue[QUEUE_N];
static unsigned g_qh, g_qn;
static struct frame g_sticky;
static int g_bus_fd = -1;
static uint32_t g_seq;
static unsigned long g_frames_sent, g_frames_dropped;
static bus_tick_cb_t g_tick;

/* libiap2client */
typedef void *(*cli_connect_fn)(const char *path, int flags);
typedef void (*cli_disconnect_fn)(void *h);
typedef int (*cli_raw_fn)(void *h, const void *buf, size_t len);
static cli_connect_fn g_cli_connect;
static cli_disconnect_fn g_cli_disconnect;
static cli_raw_fn g_cli_raw;
static void *g_cli;
static unsigned g_cli_gen;         /* worker-owned, valid while g_cli is set */
static char g_cli_dev[160];

static pthread_mutex_t g_logm = PTHREAD_MUTEX_INITIALIZER;

/* The shared module is not thread-safe: every call into it holds g_rgd. Its
 * sends are queued and go out after g_rgd is released, so no lock is ever
 * held across a message into mm-ipod. */
static pthread_mutex_t g_rgd = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_reset_pending;
#define OUTBOX_N 4
static uint8_t g_outbox[OUTBOX_N][512];
static size_t g_outbox_len[OUTBOX_N];
static unsigned g_outbox_n;
static int g_state_dirty = 1;

/* ------------------------------------------------------------------------ */
/* Log: bounded file in RAM, no phone text (see log_write). */

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static void vlog(const char *level, const char *module, const char *fmt, va_list ap)
{
    char line[512];
    int n, fd;
    struct stat st;
    uint64_t t = now_ms();
    n = snprintf(line, sizeof(line), "%lu.%03u %s %s: ", (unsigned long)(t / 1000u), (unsigned)(t % 1000u),
                 level, module);
    if (n < 0 || n >= (int)sizeof(line)) return;
    vsnprintf(line + n, sizeof(line) - (size_t)n, fmt, ap);
    n = (int)strlen(line);
    if (n > (int)sizeof(line) - 2) n = (int)sizeof(line) - 2;
    line[n++] = '\n';
    pthread_mutex_lock(&g_logm);
    if (stat(RGD_LOG, &st) == 0 && st.st_size > RGD_LOG_MAX) rename(RGD_LOG, RGD_LOG ".1");
    fd = open(RGD_LOG, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        ssize_t w = write(fd, line, (size_t)n);
        (void)w;
        close(fd);
    }
    pthread_mutex_unlock(&g_logm);
}

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vlog("I", LOG_MODULE, fmt, ap);
    va_end(ap);
}

/* Shared module logging. Formats that quote a string ("%s" in quotes) carry
 * phone text (roads, destinations, maneuver and lane descriptions, the source
 * app): never written. DEBUG is off. */
void log_write(log_level_t level, const char *module, const char *fmt, ...)
{
    va_list ap;
    if (level < LOG_LEVEL_INFO || !fmt) return;
    if (strstr(fmt, "\"%s\"") || strstr(fmt, "[%s]")) return;
    va_start(ap, fmt);
    vlog(level >= LOG_LEVEL_ERROR ? "E" : level == LOG_LEVEL_WARN ? "W" : "I", module ? module : "-", fmt, ap);
    va_end(ap);
}

void log_hexdump(log_level_t level, const char *module, const char *prefix,
                 const uint8_t *data, size_t len, size_t max_bytes)
{
    (void)level; (void)module; (void)prefix; (void)data; (void)len; (void)max_bytes;
}

/* ------------------------------------------------------------------------ */
/* Framework shim for rgd_hook.c */

hook_context_t *hook_framework_get_context(void) { return &g_ctx; }
bool hook_is_ready(void) { return g_installed && g_accepted && g_cli != NULL; }
bool hook_is_active(void) { return g_installed != 0; }
uint16_t hook_get_component_id(void) { return g_component; }

uint8_t *hook_identify_grow(hook_context_t *ctx, size_t len, size_t new_len, size_t *out_cap)
{
    (void)ctx; (void)len; (void)new_len; (void)out_cap;
    return NULL;
}

/* Called with g_rgd held: queue only. */
static hook_result_t outbox_put(const uint8_t *frame, size_t n)
{
    if (!g_cli || !g_cli_raw) return HOOK_ERR_INIT;
    if (!n || n > sizeof(g_outbox[0])) return HOOK_ERR_PARAM;
    if (g_outbox_n == OUTBOX_N) return HOOK_ERR_IO;
    memcpy(g_outbox[g_outbox_n], frame, n);
    g_outbox_len[g_outbox_n++] = n;
    return HOOK_OK;
}

hook_result_t hook_inject_message(uint16_t msgid, const uint8_t *payload, size_t payload_len)
{
    uint8_t buf[512];
    size_t n = iap2_build_frame(buf, sizeof(buf), msgid, payload, payload_len);
    return outbox_put(buf, n);
}

hook_result_t hook_inject_frame(const uint8_t *frame, size_t len)
{
    return frame ? outbox_put(frame, len) : HOOK_ERR_PARAM;
}

/* The tap may advance identification while the worker is outside g_q.
 * A disconnect can still send its stop on the retiring generation. */
static int same_round(unsigned gen)
{
    int match;
    pthread_mutex_lock(&g_q);
    match = gen == g_gen;
    pthread_mutex_unlock(&g_q);
    return match;
}

/* Worker only, g_rgd not held. */
static void outbox_flush(void)
{
    uint8_t buf[OUTBOX_N][512];
    size_t len[OUTBOX_N];
    unsigned n, i;
    pthread_mutex_lock(&g_rgd);
    n = g_outbox_n;
    for (i = 0; i < n; i++) { memcpy(buf[i], g_outbox[i], g_outbox_len[i]); len[i] = g_outbox_len[i]; }
    g_outbox_n = 0;
    pthread_mutex_unlock(&g_rgd);
    for (i = 0; i < n; i++) {
        uint16_t id = (uint16_t)((buf[i][4] << 8) | buf[i][5]);
        if (!same_round(g_cli_gen)) continue;  /* queued on the previous client */
        if (!g_cli || g_cli_raw(g_cli, buf[i], len[i]) == -1) {
            say("send 0x%04x failed", id);
            continue;
        }
        if (id == IAP2_MSG_ROUTE_GUIDANCE_START) g_starts++;
        say("sent 0x%04x (%u bytes) on %s", id, (unsigned)len[i], g_cli_dev);
        g_state_dirty = 1;
    }
}

/* With g_rgd held: a StartIdentification seen by the tap clears the module
 * before anything else touches it. */
static void sync_reset(void)
{
    if (!g_reset_pending) return;
    g_reset_pending = 0;
    g_outbox_n = 0;
    if (rgd_module_def.on_state) rgd_module_def.on_state(&g_ctx, HOOK_EVENT_IDENTIFY_START, NULL);
}

/* ------------------------------------------------------------------------ */
/* Bus client: the same frames as the wireless hook's bus.c. */

void bus_set_periodic_tick(bus_tick_cb_t cb) { g_tick = cb; }
void bus_add_periodic_tick(bus_tick_cb_t cb) { g_tick = cb; }
void bus_remove_periodic_tick(bus_tick_cb_t cb) { if (g_tick == cb) g_tick = NULL; }
bool bus_is_connected(void) { return g_bus_fd >= 0; }
void bus_set_sticky(uint16_t type, bool sticky) { (void)type; (void)sticky; }
void bus_set_policy(uint16_t type, bus_policy_t policy) { (void)type; (void)policy; }

static void frame_free(struct frame *f)
{
    free(f->data);
    memset(f, 0, sizeof(*f));
}

hook_result_t bus_send(uint16_t type, uint8_t flags, const uint8_t *payload, uint32_t len)
{
    uint8_t *copy;
    if (len > BUS_MAX_PAYLOAD || (len && !payload)) return HOOK_ERR_PARAM;
    pthread_mutex_lock(&g_bus);
    if (type == EVT_RGD_UPDATE && (flags & BUS_FLAG_STICKY)) {
        copy = (uint8_t *)malloc(len ? len : 1);
        if (copy) {
            frame_free(&g_sticky);
            memcpy(copy, payload, len);
            g_sticky.type = type; g_sticky.flags = flags; g_sticky.len = len; g_sticky.data = copy;
        }
    }
    if (g_bus_fd >= 0) {
        copy = (uint8_t *)malloc(len ? len : 1);
        if (copy) {
            struct frame *f;
            if (g_qn == QUEUE_N) {                   /* drop the oldest */
                frame_free(&g_queue[g_qh]);
                g_qh = (g_qh + 1) % QUEUE_N;
                g_qn--;
                g_frames_dropped++;
            }
            f = &g_queue[(g_qh + g_qn) % QUEUE_N];
            memcpy(copy, payload, len);
            f->type = type; f->flags = flags; f->len = len; f->data = copy;
            g_qn++;
        } else {
            g_frames_dropped++;
        }
    }
    pthread_mutex_unlock(&g_bus);
    pthread_cond_signal(&g_cv);
    return HOOK_OK;
}

void bus_text_begin_with(bus_text_builder_t *b, const char *object_name, uint8_t *buf, uint32_t cap)
{
    b->buf = buf; b->cap = cap; b->len = 0; b->own_buf = false; b->overflow = false;
    if (object_name && object_name[0]) {
        bus_text_raw(b, "@");
        bus_text_raw(b, object_name);
        bus_text_raw(b, "\n");
    }
}

hook_result_t bus_text_begin_heap(bus_text_builder_t *b, const char *object_name, uint32_t cap)
{
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) return HOOK_ERR_MEMORY;
    bus_text_begin_with(b, object_name, buf, cap);
    b->own_buf = true;
    return HOOK_OK;
}

void bus_text_free(bus_text_builder_t *b)
{
    if (b && b->own_buf && b->buf) { free(b->buf); b->buf = NULL; b->own_buf = false; }
}

static void bt_append(bus_text_builder_t *b, const char *s, size_t n)
{
    if (b->overflow) return;
    if (b->len + n > b->cap) { b->overflow = true; return; }
    memcpy(b->buf + b->len, s, n);
    b->len += (uint32_t)n;
}

static void bt_sanitized(bus_text_builder_t *b, const char *s)
{
    while (s && *s) {
        char c = *s++;
        bt_append(b, (unsigned char)c < 0x20 ? " " : &c, 1);
    }
}

static void bt_key(bus_text_builder_t *b, const char *key, char t)
{
    char sep[3] = { ':', t, ':' };
    bt_append(b, key, strlen(key));
    bt_append(b, sep, 3);
}

void bus_text_str(bus_text_builder_t *b, const char *key, const char *value)
{
    if (!b || !key) return;
    bt_key(b, key, 's');
    bt_sanitized(b, value ? value : "");
    bt_append(b, "\n", 1);
}

void bus_text_int(bus_text_builder_t *b, const char *key, int64_t value)
{
    char num[32];
    int n;
    if (!b || !key) return;
    n = snprintf(num, sizeof(num), "%lld", (long long)value);
    if (n <= 0) return;
    bt_key(b, key, 'n');
    bt_append(b, num, (size_t)n);
    bt_append(b, "\n", 1);
}

void bus_text_uint(bus_text_builder_t *b, const char *key, uint64_t value)
{
    char num[32];
    int n;
    if (!b || !key) return;
    n = snprintf(num, sizeof(num), "%llu", (unsigned long long)value);
    if (n <= 0) return;
    bt_key(b, key, 'n');
    bt_append(b, num, (size_t)n);
    bt_append(b, "\n", 1);
}

void bus_text_bool(bus_text_builder_t *b, const char *key, bool value)
{
    if (!b || !key) return;
    bt_key(b, key, 'b');
    bt_append(b, value ? "true" : "false", value ? 4 : 5);
    bt_append(b, "\n", 1);
}

void bus_text_fmt(bus_text_builder_t *b, const char *key, char type, const char *fmt, ...)
{
    char scratch[512];
    va_list ap;
    int n;
    if (!b || !key || !fmt) return;
    va_start(ap, fmt);
    n = vsnprintf(scratch, sizeof(scratch), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    bt_key(b, key, type);
    bt_sanitized(b, scratch);
    bt_append(b, "\n", 1);
}

void bus_text_raw(bus_text_builder_t *b, const char *line)
{
    if (b && line) bt_append(b, line, strlen(line));
}

hook_result_t bus_send_text(uint16_t type, uint8_t flags, bus_text_builder_t *b)
{
    hook_result_t r;
    if (!b || !b->buf) return HOOK_ERR_PARAM;
    if (b->overflow) { bus_text_free(b); return HOOK_ERR_MEMORY; }
    r = bus_send(type, (uint8_t)(flags & ~BUS_FLAG_BINARY), b->buf, b->len);
    bus_text_free(b);
    return r;
}

static int write_all(int fd, const void *p, size_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    while (n) {
        ssize_t w = send(fd, b, n, MSG_NOSIGNAL);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        b += w;
        n -= (size_t)w;
    }
    return 0;
}

static int send_frame(int fd, uint16_t type, uint8_t flags, const uint8_t *p, uint32_t len)
{
    uint8_t h[16];
    rgd_bus_header(h, g_seq++, type, flags, len);
    if (write_all(fd, h, sizeof(h))) return -1;
    return len ? write_all(fd, p, len) : 0;
}

static void bus_close(const char *why)
{
    int fd;
    pthread_mutex_lock(&g_bus);
    fd = g_bus_fd;
    g_bus_fd = -1;
    while (g_qn) { frame_free(&g_queue[g_qh]); g_qh = (g_qh + 1) % QUEUE_N; g_qn--; }
    g_qh = 0;
    pthread_mutex_unlock(&g_bus);
    if (fd >= 0) {
        close(fd);
        say("bus closed (%s)", why);
        g_state_dirty = 1;
    }
}

static int bus_connect(void)
{
    static const char hello[] = "ver:n:1\nproto:s:carplay_bus\n";
    struct sockaddr_in a;
    struct pollfd pfd;
    struct timeval tv;
    int fd, err = 0, fl;
    socklen_t el = sizeof(err);
    struct frame snap;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(BUS_TCP_PORT);
    a.sin_addr.s_addr = htonl(0x7f000001u);
    fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
        if (errno != EINPROGRESS) { close(fd); return -1; }
        pfd.fd = fd; pfd.events = POLLOUT; pfd.revents = 0;
        if (poll(&pfd, 1, 500) != 1 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) != 0 || err) {
            close(fd);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
    tv.tv_sec = 1; tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    /* HELLO and the sticky snapshot go out before the fd is published. */
    memset(&snap, 0, sizeof(snap));
    pthread_mutex_lock(&g_bus);
    if (g_sticky.data) {
        snap = g_sticky;
        snap.data = (uint8_t *)malloc(g_sticky.len ? g_sticky.len : 1);
        if (snap.data) memcpy(snap.data, g_sticky.data, g_sticky.len);
    }
    pthread_mutex_unlock(&g_bus);
    if (send_frame(fd, EVT_HELLO, 0, (const uint8_t *)hello, sizeof(hello) - 1) ||
        (snap.data && send_frame(fd, snap.type, snap.flags, snap.data, snap.len))) {
        free(snap.data);
        close(fd);
        return -1;
    }
    free(snap.data);
    pthread_mutex_lock(&g_bus);
    g_bus_fd = fd;
    pthread_mutex_unlock(&g_bus);
    say("bus connected to 127.0.0.1:%d", BUS_TCP_PORT);
    g_state_dirty = 1;
    return 0;
}

/* Worker only. want: a wired session exists or a frame is waiting. */
static void bus_service(int want)
{
    static uint64_t next_try;
    static unsigned backoff = 2000;
    uint64_t t = now_ms();
    int fd;

    if (g_bus_fd < 0) {
        int sticky_waiting;
        pthread_mutex_lock(&g_bus);
        sticky_waiting = g_sticky.data != NULL;
        pthread_mutex_unlock(&g_bus);
        if (!want || !sticky_waiting || t < next_try) return;
        if (bus_connect() != 0) {
            next_try = t + backoff;
            if (backoff < 10000) backoff += 2000;
            return;
        }
        backoff = 2000;
    }
    fd = g_bus_fd;
    for (;;) {
        struct frame f;
        pthread_mutex_lock(&g_bus);
        if (!g_qn) { pthread_mutex_unlock(&g_bus); break; }
        f = g_queue[g_qh];
        memset(&g_queue[g_qh], 0, sizeof(f));
        g_qh = (g_qh + 1) % QUEUE_N;
        g_qn--;
        pthread_mutex_unlock(&g_bus);
        if (send_frame(fd, f.type, f.flags, f.data, f.len)) {
            free(f.data);
            bus_close("send failed");
            next_try = t + backoff;
            return;
        }
        free(f.data);
        g_frames_sent++;
    }
    {
        /* The HMI only reads; EOF means it closed or replaced us. */
        struct pollfd pfd;
        pfd.fd = fd; pfd.events = POLLIN; pfd.revents = 0;
        if (poll(&pfd, 1, 0) == 1) {
            uint8_t sink[256];
            ssize_t r = recv(fd, sink, sizeof(sink), 0);
            if (r <= 0) {
                bus_close(r == 0 ? "closed by the HMI" : "receive error");
                next_try = t + 5000;
                return;
            }
        }
    }
    if (!want) {
        pthread_mutex_lock(&g_bus);
        fd = g_qn;
        pthread_mutex_unlock(&g_bus);
        if (!fd) bus_close("wired session ended");
    }
}

/* ------------------------------------------------------------------------ */
/* libiap2client: our own /dev/ipodN only. */

static int owned_by_us(void *h)
{
#ifdef __QNXNTO__
    struct _server_info si;
    int coid = *(int *)h;
    if (ConnectServerInfo(0, coid, &si) != coid) return 0;
    return si.pid == getpid();
#else
    (void)h;
    return 1;
#endif
}

static void client_open(unsigned gen)
{
    char dev[sizeof(g_cli_dev)];
    int i;
    if (g_cli || !g_accepted || !same_round(gen)) return;
    if (!g_cli_connect) {
        void *lib = dlopen("libiap2client.so.1", RTLD_NOW);
        if (!lib) { say("libiap2client.so.1 not loadable"); return; }
        g_cli_connect = (cli_connect_fn)dlsym(lib, "iap2_connect");
        g_cli_disconnect = (cli_disconnect_fn)dlsym(lib, "iap2_disconnect");
        g_cli_raw = (cli_raw_fn)dlsym(lib, "iap2_raw_msg_send");
        if (!g_cli_connect || !g_cli_disconnect || !g_cli_raw) {
            g_cli_connect = NULL;
            say("libiap2client.so.1 lacks iap2_connect/iap2_raw_msg_send");
            return;
        }
    }
    for (i = 0; i < 4; i++) {
        void *h;
        snprintf(dev, sizeof(dev), RGD_DEV_FMT, i);
        if (access(dev, F_OK) != 0) continue;
        h = g_cli_connect(dev, O_RDWR);
        if (!h) continue;
        if (owned_by_us(h)) {
            /* The tap can see another StartIdentification during connect.
             * Publish only to the same round. Never call the driver under g_q. */
            pthread_mutex_lock(&g_q);
            if (!g_accepted || gen != g_gen) {
                pthread_mutex_unlock(&g_q);
                g_cli_disconnect(h);
                return;
            }
            g_cli = h;
            g_cli_gen = gen;
            pthread_mutex_unlock(&g_q);
            snprintf(g_cli_dev, sizeof(g_cli_dev), "%s", dev);
            say("client on %s", g_cli_dev);
            g_state_dirty = 1;
            return;
        }
        g_cli_disconnect(h);
    }
}

static void client_close(void)
{
    if (!g_cli) return;
    g_cli_disconnect(g_cli);
    g_cli = NULL;
    g_cli_dev[0] = 0;
    g_state_dirty = 1;
}

/* ------------------------------------------------------------------------ */
/* Receive tap (driver receive thread). */

static void on_link_msg(void *u, uint16_t id, const uint8_t *msg, size_t len)
{
    (void)u;
    if (id == RGD_MSG_IDENT_START) {
        /* Before the driver answers with its identification: the new cycle
         * must not inherit route or start state (sync_reset runs first in
         * the identification wrapper or the worker, whichever is earlier). */
        g_gen++;
        g_ev_accepted = 0;
        g_ring_count = 0;
        g_accepted = 0;
        g_appended_round = 0;
        g_transport_round = 0;
        g_usb_clear = 1;                            /* a new plug-in: no address yet */
        g_reset_pending = 1;
        return;
    }
    if (id == RGD_MSG_IDENT_ACCEPTED) {
        g_accepted = 1;
        g_ev_accepted = 1;
        return;
    }
    if (id == RGD_MSG_IDENT_REJECTED) {
        g_accepted = 0;
        g_ev_accepted = 0;
        /* The driver's retry goes out without the newest addition: route
         * guidance first, then 0x4E0E. */
        if (g_appended_round) {
            g_append_on = 0;
            g_ev_rejected = 2;
        } else if (g_transport_round) {
            g_transport_on = 0;
            g_ev_rejected = 3;
        } else {
            g_ev_rejected = 1;
        }
        return;
    }
    if (len > RING_DATA) { g_ring_drop++; return; }
    if (g_ring_count == RING_N) { g_ring_drop++; return; }
    {
        struct ring_entry *e = &g_ring[(g_ring_head + g_ring_count) % RING_N];
        e->gen = g_gen;
        e->id = id;
        e->len = (uint16_t)len;
        memcpy(e->data, msg, len);
        g_ring_count++;
    }
}

static void tap_feed(const uint8_t *buf, size_t n)
{
    pthread_mutex_lock(&g_q);
    rgd_link_feed(&g_link, buf, n, on_link_msg, NULL);
    pthread_mutex_unlock(&g_q);
    pthread_cond_signal(&g_cv);
}

static void *tap_memcpy(void *d, const void *s, size_t n)
{
    void *ret = __builtin_return_address(0);
    memcpy(d, s, n);
    if ((uintptr_t)ret == g_recv_ret && n >= 9 && n <= 65536) tap_feed((const uint8_t *)d, n);
    return d;
}

/* ------------------------------------------------------------------------ */
/* Identification and config wrappers (driver threads). */

static int ident_builder(void *ctx, void *pkt)
{
    int rc = g_orig_builder(ctx, pkt);
    uint8_t scratch[320];
    const uint8_t *params = NULL, *val;
    size_t plen = 0, nl, vlen = 0;
    uint16_t want;

    if (rc == -1 || !pkt) return rc;
    /* Parameters so far: base at pkt+36 (link header skipped), length at pkt+40. */
    {
        uintptr_t base = *(volatile uint32_t *)((uint8_t *)pkt + 36);
        uint16_t len = *(volatile uint16_t *)((uint8_t *)pkt + 40);
        if (base && len < 4096) { params = (const uint8_t *)base + 6; plen = len; }
    }
    /* 0.8.2: a rejection of this identification is blamed on 0x4E0E only
     * when it is really in the received-message list (parameter 7). */
    g_transport_round = params && rgd_params_list_has(params, plen, 0x0007, RGD_MSG_TRANSPORT_ID);
    if (!g_append_on || !rgd_module_def.on_identify) return rc;
    want = rgd_free_component_id(params, plen, 0x0010);
    /* A 0x1E carrying only the identifier makes the shared patcher adopt it
     * and replace the parameter with the full component. */
    scratch[0] = 0x40; scratch[1] = 0x40; scratch[2] = 0; scratch[3] = 16;
    scratch[4] = 0x1d; scratch[5] = 0x01;
    scratch[6] = 0; scratch[7] = 10; scratch[8] = 0; scratch[9] = 0x1e;
    scratch[10] = 0; scratch[11] = 6; scratch[12] = 0; scratch[13] = 0;
    scratch[14] = (uint8_t)(want >> 8); scratch[15] = (uint8_t)want;
    pthread_mutex_lock(&g_rgd);
    sync_reset();
    nl = rgd_module_def.on_identify(&g_ctx, scratch, 16, sizeof(scratch));
    pthread_mutex_unlock(&g_rgd);
    val = rgd_ident_param(scratch, nl, 0x001e, &vlen);
    if (!val || vlen < 6) {
        say("identification: component not built; stock identification sent");
        return rc;
    }
    if (g_addparam(ctx, pkt, 0x001e, val, vlen) != 0) {
        say("identification: no room for the component; stock identification sent");
        return rc;
    }
    g_component = want;
    g_appended_round = 1;
    g_appends++;
    g_state_dirty = 1;
    say("identification: RouteGuidanceDisplayComponent 0x%04x appended (%u bytes)", want, (unsigned)vlen + 4);
    return rc;
}

static char *cfg_find(void *cfg, const char *section, const char *key)
{
    char *stock = g_cfg_real(cfg, section, key);
    if (!section || !key || strcmp(section, "ident") != 0) return stock;
    if (strcmp(key, "recvmsgs") == 0) {
        static const char *const lists[4] = {
            NULL, RGD_RECV_MSGS, RGD_RECV_TRANSPORT, RGD_RECV_TRANSPORT "," RGD_RECV_MSGS,
        };
        const char *ours = lists[(g_append_on ? 1 : 0) | (g_transport_on ? 2 : 0)];
        return ours ? (char *)rgd_cfg_merge(stock, ours, g_recv_buf, sizeof(g_recv_buf)) : stock;
    }
    if (g_append_on && strcmp(key, "sendmsgs") == 0)
        return (char *)rgd_cfg_merge(stock, RGD_SEND_MSGS, g_send_buf, sizeof(g_send_buf));
    return stock;
}

/* ------------------------------------------------------------------------ */
/* Worker */

static void write_state(void)
{
    FILE *f = fopen(RGD_STATE ".new", "w");
    if (!f) return;
    fprintf(f, "profile=%s\ninstalled=%d\nappend=%d\ncomponent=0x%04x\nappended=%lu\naccepted=%lu\n"
               "rejected=%lu\nstart_sent=%lu\nroute_messages=%lu\nclient=%s\nbus=%s\nframes_sent=%lu\n"
               "frames_dropped=%lu\nring_dropped=%lu\nlink_packets=%lu\ntransport=%d\nusb_ids=%lu\n"
               "usb_ids_bad=%lu\n",
            g_prof ? g_prof->name : "-", g_installed, g_append_on, g_component, g_appends, g_accepts,
            g_rejects, g_starts, g_route_msgs, g_cli ? g_cli_dev : "-", g_bus_fd >= 0 ? "up" : "down",
            g_frames_sent, g_frames_dropped, g_ring_drop, g_link.packets, g_transport_on, g_usb_ids,
            g_usb_bad);
    fclose(f);
    rename(RGD_STATE ".new", RGD_STATE);
}

/* 0.8.2: the phone's Bluetooth address for the wireless daemon. The log
 * never carries the address. */
static void usb_phone(const uint8_t *msg, size_t len)
{
    uint8_t a[6];
    FILE *f;
    int r = rgd_transport_bt(msg, len, a);
    g_state_dirty = 1;
    if (r != 0) {
        g_usb_bad++;
        say("USB phone: 0x4E0E %s", r < 0 ? "without a Bluetooth identifier" : "Bluetooth identifier is not an address");
        return;
    }
    f = fopen(RGD_USB_PHONE ".new", "w");
    if (!f) {
        say("USB phone: Bluetooth address received; %s not writable", RGD_USB_PHONE);
        return;
    }
    fprintf(f, "bt:%02X:%02X:%02X:%02X:%02X:%02X\n", a[0], a[1], a[2], a[3], a[4], a[5]);
    if (fclose(f) != 0 || rename(RGD_USB_PHONE ".new", RGD_USB_PHONE) != 0) {
        unlink(RGD_USB_PHONE ".new");
        say("USB phone: Bluetooth address received; could not write %s", RGD_USB_PHONE);
        return;
    }
    g_usb_ids++;
    say("USB phone: Bluetooth address received (for the wireless daemon)");
}

static void dispatch(uint16_t id, const uint8_t *msg, size_t len)
{
    iap2_frame_t fr;
    if (id == RGD_MSG_TRANSPORT_ID) {
        usb_phone(msg, len);
        return;
    }
    memset(&fr, 0, sizeof(fr));
    if (!rgd_module_def.on_message || !iap2_find_frame(msg, len, &fr) || fr.offset != 0) return;
    g_route_msgs++;
    g_state_dirty = 1;
    pthread_mutex_lock(&g_rgd);
    sync_reset();
    g_ctx.direction = MSG_DIR_INCOMING;
    g_ctx.msgid = id;
    g_ctx.raw_buf = msg;
    g_ctx.raw_len = len;
    rgd_module_def.on_message(&g_ctx, &fr);
    g_ctx.raw_buf = NULL;
    g_ctx.raw_len = 0;
    pthread_mutex_unlock(&g_rgd);
}

/* One pass; returns after the queue is empty. */
static void worker_pass(void)
{
    static uint8_t buf[RING_DATA];
    static uint64_t last_tick, last_state;
    uint64_t t;
    unsigned gen;
    for (;;) {
        uint16_t id = 0, len = 0;
        int have = 0, acc, rej, clear;
        pthread_mutex_lock(&g_q);
        gen = g_gen;
        acc = g_ev_accepted; g_ev_accepted = 0;
        rej = g_ev_rejected; g_ev_rejected = 0;
        clear = g_usb_clear; g_usb_clear = 0;
        while (g_ring_count) {
            struct ring_entry *e = &g_ring[g_ring_head];
            g_ring_head = (g_ring_head + 1) % RING_N;
            g_ring_count--;
            if (e->gen != g_gen) continue;
            id = e->id; len = e->len;
            memcpy(buf, e->data, len);
            have = 1;
            break;
        }
        pthread_mutex_unlock(&g_q);
        if (clear) unlink(RGD_USB_PHONE);
        /* An ipodN name may survive re-identification. Retire our handle
         * before processing a fresh acceptance from the same batch. Keep
         * rejection notifications for the persistent fallback below. */
        if (clear || rej) {
            client_close();
            pthread_mutex_lock(&g_rgd);
            g_ctx.identify_accepted = false;
            sync_reset();
            pthread_mutex_unlock(&g_rgd);
        }
        if (acc && g_accepted && same_round(gen)) {
            g_accepts++;
            g_state_dirty = 1;
            say("identification accepted (component %s)", g_appended_round ? "included" : "not included");
            pthread_mutex_lock(&g_rgd);
            g_ctx.identify_accepted = true;
            pthread_mutex_unlock(&g_rgd);
            client_open(gen);
        }
        if (rej) {
            g_rejects++;
            g_state_dirty = 1;
            if (rej == 2) {
                FILE *f = fopen(RGD_REJECTED, "w");
                if (f) { fprintf(f, "rejected=%lu component=0x%04x\n", g_rejects, g_component); fclose(f); }
                say("identification rejected with the component: route guidance off (rgd.rejected); 0x4E0E stays");
            } else if (rej == 3) {
                FILE *f = fopen(RGD_USBID_REJECTED, "w");
                if (f) { fprintf(f, "rejected=%lu\n", g_rejects); fclose(f); }
                say("identification rejected with 0x4E0E: off too (usbid.rejected); stock mm-ipod from the next plug-in");
            } else {
                say("identification rejected (no component in it)");
            }
        }
        if (!have) break;
        dispatch(id, buf, len);
        outbox_flush();
    }

    t = now_ms();
    if (g_cli && access(g_cli_dev, F_OK) != 0) {
        say("%s is gone: wired session ended", g_cli_dev);
        g_accepted = 0;
        pthread_mutex_lock(&g_rgd);
        sync_reset();
        if (rgd_module_def.on_state) rgd_module_def.on_state(&g_ctx, HOOK_EVENT_DISCONNECT, NULL);
        pthread_mutex_unlock(&g_rgd);
        outbox_flush();      /* the 0x5203 stop, if the link still takes it */
        client_close();
    }
    if (t - last_tick >= 1000) {
        last_tick = t;
        if (g_accepted && !g_cli) client_open(gen);
        pthread_mutex_lock(&g_rgd);
        sync_reset();
        if (g_tick) g_tick();
        pthread_mutex_unlock(&g_rgd);
        outbox_flush();
    }
    bus_service(g_cli != NULL);
    if (g_state_dirty && t - last_state >= 1000) {
        last_state = t;
        g_state_dirty = 0;
        write_state();
    }
}

static void *worker(void *arg)
{
    sigset_t all;
    (void)arg;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    for (;;) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 200 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        pthread_mutex_lock(&g_q);
        if (!g_ring_count && !g_ev_accepted && !g_ev_rejected) pthread_cond_timedwait(&g_cv, &g_q, &ts);
        pthread_mutex_unlock(&g_q);
        worker_pass();
    }
    return NULL;
}

/* ------------------------------------------------------------------------ */
/* Install (finder thread, after the driver is loaded). */

static uint32_t mem_rd(void *u, uint32_t a) { (void)u; return *(volatile uint32_t *)(uintptr_t)a; }
static void mem_wr(void *u, uint32_t a, uint32_t v)
{
    (void)u;
    __sync_synchronize();
    *(volatile uint32_t *)(uintptr_t)a = v;
    __sync_synchronize();
}

static int install(void *h)
{
    Dl_info di;
    void *mod = dlsym(h, "ipod_module");
    void *add = dlsym(h, "packet_addparam_blob");
    char why[96];
    struct stat st;
    uintptr_t base;
    const char *slash;
    rgd_mem_t m = { mem_rd, mem_wr, NULL };
    rgd_hooks_t hk;
    pthread_t th;
    pthread_attr_t at;

    if (!mod || !add || !dladdr(mod, &di) || !di.dli_fbase || !di.dli_fname) {
        say("driver symbols not found; stock wired iAP2");
        return -1;
    }
    base = (uintptr_t)di.dli_fbase;
    slash = strrchr(di.dli_fname, '/');
    if (strcmp(slash ? slash + 1 : di.dli_fname, DRIVER_NAME) != 0) {
        say("unexpected driver object; stock wired iAP2");
        return -1;
    }
    if (stat(di.dli_fname, &st) != 0) {
        say("driver unreadable; stock wired iAP2");
        return -1;
    }
    if (!(g_prof = rgd_profile_by_size((uint32_t)st.st_size))) {
        say("driver of %lu bytes is not a known build; stock wired iAP2", (unsigned long)st.st_size);
        return -1;
    }
    if ((uintptr_t)mod != base + g_prof->ipod_module || (uintptr_t)add != base + RGD_DRV_ADDPARAM_BLOB) {
        say("driver exports do not match %s; stock wired iAP2", g_prof->name);
        return -1;
    }
    if (rgd_plan(&m, (uint32_t)base, g_prof, &g_plan, why, sizeof(why)) != 0) {
        say("driver layout check failed (%s); stock wired iAP2", why);
        return -1;
    }
    {
        Dl_info ci;
        if (!dladdr((void *)(uintptr_t)RGD_EXE_CFG_FIND, &ci) || !ci.dli_sname ||
            strcmp(ci.dli_sname, "ipod_cfg_find") != 0 || (uintptr_t)ci.dli_saddr != RGD_EXE_CFG_FIND) {
            say("mm-ipod ipod_cfg_find not at 0x%x; stock wired iAP2", RGD_EXE_CFG_FIND);
            return -1;
        }
    }
    g_orig_builder = (builder_fn)(uintptr_t)g_plan.orig_builder;
    g_addparam = (addparam_fn)(uintptr_t)g_plan.addparam;
    g_cfg_real = (cfg_find_fn)(uintptr_t)RGD_EXE_CFG_FIND;
    g_recv_ret = g_plan.recv_ret;
    rgd_link_init(&g_link);
    g_ctx.direction = MSG_DIR_INCOMING;

    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, worker, NULL) != 0) {
        pthread_attr_destroy(&at);
        say("worker thread not started; stock wired iAP2");
        return -1;
    }
    pthread_attr_destroy(&at);

    hk.ident_builder = (uint32_t)(uintptr_t)ident_builder;
    hk.cfg_find = (uint32_t)(uintptr_t)cfg_find;
    hk.memcpy_tap = (uint32_t)(uintptr_t)tap_memcpy;
    hk.group_name = (uint32_t)(uintptr_t)g_group_name;
    hk.group_msgs = (uint32_t)(uintptr_t)g_group_msgs;
    hk.devn_msgs = (uint32_t)(uintptr_t)g_devn_msgs;
    hk.transport_name = (uint32_t)(uintptr_t)g_transport_name;
    g_installed = 1;                                  /* before the tap can run */
    if (rgd_apply(&m, &g_plan, &hk) != 5) {
        g_installed = 0;
        say("patch did not read back; stock wired iAP2");
        return -1;
    }
    g_state_dirty = 1;
    say("installed for %s: identification, groups 0x52 and 0x4E, [ident] lists, receive tap (route guidance %s)",
        g_prof->name, g_append_on ? "on" : "off: rgd.rejected");
    return 0;
}

static void *finder(void *arg)
{
    sigset_t all;
    int waited = 0;
    (void)arg;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    usleep(20000);
    while (waited < 60000) {
        void *h = dlopen(DRIVER_NAME, RTLD_NOW | RTLD_NOLOAD);
        if (h) {
            /* Kept open: the patches point into it. */
            install(h);
            return NULL;
        }
        usleep(5000);
        waited += 5;
    }
    say("%s never loaded; nothing patched", DRIVER_NAME);
    return NULL;
}

#ifndef RGD_HOST_TEST
static int running_stock_copy(void)
{
    char path[256];
    int fd = open("/proc/self/exefile", O_RDONLY);
    ssize_t n;
    size_t sl = strlen(STOCK_SUFFIX);
    if (fd < 0) return 0;
    n = read(fd, path, sizeof(path) - 1);
    close(fd);
    if (n <= 0) return 0;
    path[n] = 0;
    while (n > 0 && (path[n - 1] == '\n' || path[n - 1] == 0)) path[--n] = 0;
    return (size_t)n > sl && strcmp(path + n - sl, STOCK_SUFFIX) == 0;
}

__attribute__((constructor)) static void rgd_start(void)
{
    pthread_t th;
    pthread_attr_t at;
    /* Only in the launcher's mm-ipod; a child that inherits LD_PRELOAD does nothing. */
    if (!running_stock_copy()) return;
    if (access(RGD_USBID_REJECTED, F_OK) == 0) return;
    /* Route guidance rejected earlier: 0x4E0E alone. */
    if (access(RGD_REJECTED, F_OK) == 0) g_append_on = 0;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, finder, NULL) == 0) say("loaded (pid %d)", (int)getpid());
    pthread_attr_destroy(&at);
}
#else
/* Host tests drive the pieces directly. */
void rgd_test_reset(void)
{
    rgd_link_init(&g_link);
    g_installed = 1; g_accepted = 0; g_append_on = 1; g_appended_round = 0; g_gen = 0;
    g_ring_count = 0; g_ring_head = 0;
    g_transport_on = 1; g_transport_round = 0; g_usb_clear = 0; g_usb_ids = 0; g_usb_bad = 0;
}
void rgd_test_feed(const uint8_t *buf, size_t n) { tap_feed(buf, n); }
void rgd_test_pass(void) { worker_pass(); }
int rgd_test_ident(builder_fn orig, addparam_fn add, void *ctx, void *pkt)
{
    g_orig_builder = orig;
    g_addparam = add;
    return ident_builder(ctx, pkt);
}
char *rgd_test_cfg(cfg_find_fn real, const char *section, const char *key)
{
    g_cfg_real = real;
    return cfg_find(NULL, section, key);
}
void rgd_test_client(cli_connect_fn c, cli_disconnect_fn d, cli_raw_fn r)
{
    g_cli_connect = c; g_cli_disconnect = d; g_cli_raw = r;
}
int rgd_test_transport(int *on, int *round, unsigned long *ids, unsigned long *bad)
{
    *on = g_transport_on; *round = g_transport_round; *ids = g_usb_ids; *bad = g_usb_bad;
    return g_ev_rejected;
}
void rgd_test_set_transport_round(int on) { g_transport_round = on; }
int rgd_test_flags(int *accepted, int *append_on, unsigned long *starts, unsigned long *route_msgs)
{
    *accepted = g_accepted; *append_on = g_append_on; *starts = g_starts; *route_msgs = g_route_msgs;
    return g_cli != NULL;
}
void rgd_test_bus_connect(void) { bus_service(1); }
void *rgd_test_finder(void *a) { return finder(a); }
int rgd_test_install(void *h) { return install(h); }
#endif
