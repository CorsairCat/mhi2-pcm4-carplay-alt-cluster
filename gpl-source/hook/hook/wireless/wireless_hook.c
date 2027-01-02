#include "wireless_hook.h"
#include "pairing.h"
#include "stock210_abi.h"
#include "media.h"
#include "iap_channel.h"
#include "advertisement.h"
#include "peer_health.h"
#include "spatial103.h"
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

DEFINE_LOG_MODULE(WIRELESS);
#define CONNECTIONS 8
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static cp_pair_store *store;
static int enabled;
static void *http_server, *http_queue;
static int admission_closed, advertisement_failed;
static int session_seen;
static void (*queue_retain)(void *), (*queue_release)(void *);
static void (*queue_sync)(void *,void *,void (*)(void *));
static struct connection {
    void *http;
    int fd, commit_pending;
    void *record_pending_session;
    int record_pending_state; /* 0=none, 1=awaiting status line, 2=200 OK in flight */
    cp_pair_connection *pair;
    struct cp_peer_health health;
    /* 0.7.2: the phone's last control request and whether it was answered. */
    struct ctl_request { uint64_t at; unsigned n; int open, warned; char method[12], path[40]; } req;
    unsigned req_count;
} connections[CONNECTIONS];
/* Arrival time of the unanswered request (0 = none) and watch stage (1 s, 5 s). */
static uint64_t ctl_pending_at;
static unsigned ctl_watch_stage;
/* Copy of the open request for the watch, guarded by a spin flag that the
 * watch only tries once (never waits), and the request it reported. */
static int ctl_spin;
static struct ctl_request ctl_current;
static uint64_t ctl_warned_at;

static struct connection *find_connection(void *http, int fd)
{
    size_t i;
    for (i = 0; i < CONNECTIONS; ++i)
        if (connections[i].http && (http ? connections[i].http == http : connections[i].fd == fd))
            return &connections[i];
    return NULL;
}

static void wireless_init(void)
{
    const char *directory = getenv("CP_PAIRING_DIR");
    int err;
    if (!cp_wireless_feature_enabled("CP_WIRELESS_PAIRING")) return;
    if (!directory) directory = "/mnt/persist/carplay/pairing";
    if (!strcmp(directory, "/mnt/persist/carplay/pairing")) {
        struct stat st;
        if (mkdir("/mnt/persist/carplay", 0700) != 0 && errno != EEXIST) {
            LOG_ERROR(LOG_MODULE, "pairing parent unavailable errno=%d", errno);
            return;
        }
        if (lstat("/mnt/persist/carplay", &st) == 0 &&
            S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 077)) {
            (void)chmod("/mnt/persist/carplay", 0700);
        }
        if (lstat(directory, &st) == 0 &&
            S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 077)) {
            if (chmod(directory, 0700) == 0) {
                LOG_WARN(LOG_MODULE, "tightened loose pairing dir mode %04o -> 0700",
                         (unsigned)(st.st_mode & 0777));
            }
        }
    }
    pthread_mutex_lock(&lock);
    err = cp_pair_store_open(directory, &store);
    enabled = err == 0;
    pthread_mutex_unlock(&lock);
    if (err) LOG_ERROR(LOG_MODULE, "pairing store unavailable status=%d%s", err, ap_status(err));
    else LOG_WARN(LOG_MODULE, "stock210 pairing store ready; receiver readiness awaits guarded HTTP/media");
}

void cp_wireless_http_created(void *server)
{
    pthread_mutex_lock(&lock);
    http_server=server;
    pthread_mutex_unlock(&lock);
}

void cp_wireless_http_queue(void *server,void *queue)
{
    void *previous=NULL;
    pthread_mutex_lock(&lock);
    if(server==http_server && queue) {
        queue_retain=(void (*)(void *))dlsym(RTLD_NEXT,"dispatch_retain");
        queue_release=(void (*)(void *))dlsym(RTLD_NEXT,"dispatch_release");
        queue_sync=(void (*)(void *,void *,void (*)(void *)))dlsym(RTLD_NEXT,"dispatch_sync_f");
        if(queue_retain && queue_release && queue_sync) {
            queue_retain(queue);previous=http_queue;http_queue=queue;
        }
    }
    pthread_mutex_unlock(&lock);
    if(previous)queue_release(previous);
}

void cp_wireless_advertisement_failed(void)
{ pthread_mutex_lock(&lock);advertisement_failed=1;pthread_mutex_unlock(&lock); }

HOOK_EXPORT int carplay_wireless_receiver_ready(void)
{
    int ready;
    pthread_mutex_lock(&lock);
    ready=enabled && store && http_queue && !admission_closed && !advertisement_failed;
    pthread_mutex_unlock(&lock);
    return ready && cp_media_available() && cp_advertisement_available();
}

struct receiver_operation { void *server; unsigned operation; int result; };
static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts))return 0;
    return (uint64_t)ts.tv_sec*1000+(unsigned)ts.tv_nsec/1000000;
}
/* 0.7.2: request record. Method and path only: the address part of an RTSP
 * URI is dropped and digit runs of 6 or more become '#', so no IP, port or
 * session number reaches the log. */
#define CTL_LOG_FIRST 40
static void ctl_copy(char *out, size_t cap, const char *in, size_t n, int path)
{
    size_t i = 0, o = 0, run = 0;
    if (!in) n = 0;
    if (path) {
        size_t k;
        for (k = 0; k + 2 < n; ++k) if (in[k] == ':' && in[k + 1] == '/' && in[k + 2] == '/') {
            for (i = k + 3; i < n && in[i] != '/'; ++i) {}
            break;
        }
    }
    for (; i < n && o + 1 < cap; ++i) {
        char ch = in[i];
        int digit = ch >= '0' && ch <= '9';
        if (!(digit || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
              ch == '/' || ch == '_' || ch == '-' || ch == '.')) ch = '?';
        if (digit) {
            if (++run == 6) { o -= 5; out[o++] = '#'; continue; }
            if (run > 6) continue;
        } else run = 0;
        out[o++] = ch;
    }
    if (!o && cap > 1) out[o++] = '-';
    out[o] = 0;
}
static int response_status(struct iovec *const *vectors, const int *count)
{
    if (!vectors || !*vectors || !count || *count <= 0) return -1;
    const char *p = (const char *)(*vectors)[0].iov_base;
    size_t n = (*vectors)[0].iov_len;
    if (!p || n < 12 || (memcmp(p, "RTSP/", 5) && memcmp(p, "HTTP/", 5))) return -1;
    const char *sp = memchr(p, ' ', n < 16 ? n : 16);
    if (!sp || (size_t)(sp - p) + 4 > n) return -1;
    if (sp[1] < '1' || sp[1] > '5' || sp[2] < '0' || sp[2] > '9' || sp[3] < '0' || sp[3] > '9') return -1;
    return (sp[1] - '0') * 100 + (sp[2] - '0') * 10 + (sp[3] - '0');
}
struct ctl_note { int kind; unsigned n; uint64_t ms; int status; char method[12], path[40]; };
static void ctl_emit(const struct ctl_note *e)
{
    switch (e->kind) {
    case 1: LOG_WARN(LOG_MODULE, "control #%u %s %s not answered: next request came after %llu ms",
                     e->n, e->method, e->path, (unsigned long long)e->ms); break;
    case 2: LOG_WARN(LOG_MODULE, "control #%u %s %s -> %d in %llu ms", e->n, e->method, e->path,
                     e->status, (unsigned long long)e->ms); break;
    case 3: LOG_WARN(LOG_MODULE, "control #%u %s %s not answered: connection closed after %llu ms",
                     e->n, e->method, e->path, (unsigned long long)e->ms); break;
    case 4: LOG_WARN(LOG_MODULE, "control #%u %s %s still not answered after %llu ms",
                     e->n, e->method, e->path, (unsigned long long)e->ms); break;
    case 5: LOG_WARN(LOG_MODULE, "control connection closed after %u requests", e->n); break;
    default: break;
    }
}
static void ctl_fill(struct ctl_note *e, int kind, const struct ctl_request *r, uint64_t ms)
{
    e->kind = kind; e->n = r->n; e->ms = ms; e->status = 0;
    memcpy(e->method, r->method, sizeof(e->method));
    memcpy(e->path, r->path, sizeof(e->path));
}
void cp_wireless_control_watch(void)
{
    uint64_t at = __sync_fetch_and_add(&ctl_pending_at, 0), now, age;
    unsigned want, stage;
    struct ctl_note e;
    if (!at) return;
    now = monotonic_ms();
    age = now > at ? now - at : 0;
    want = age >= 5000 ? 2 : age >= 1000 ? 1 : 0;
    stage = __sync_fetch_and_add(&ctl_watch_stage, 0);
    if (!want || stage >= want || !__sync_bool_compare_and_swap(&ctl_watch_stage, stage, want)) return;
    memset(&e, 0, sizeof(e));
    e.kind = 4; e.ms = age;
    strcpy(e.method, "?"); strcpy(e.path, "?");
    if (!__sync_lock_test_and_set(&ctl_spin, 1)) {
        if (ctl_current.at == at) ctl_fill(&e, 4, &ctl_current, age);
        __sync_lock_release(&ctl_spin);
    }
    __sync_lock_test_and_set(&ctl_warned_at, at);
    ctl_emit(&e);
}

static void receiver_on_queue(void *opaque)
{
    struct receiver_operation *op=opaque;
    unsigned i;
    /* 1=idle stop, 2=resume, 3=wired drain, 4=read-only status,
     * 5=sample peer health / shutdown only its silent authenticated socket.
     * Every SETUP
     * and connection finalizer runs on this same retained stock HTTP queue. */
    pthread_mutex_lock(&lock);
    if(op->operation==4 || op->operation==5) {
        unsigned flags=0;
        for(i=0;i<CONNECTIONS;++i) {
            struct connection *c=&connections[i];
            void *context=c->http?cp210_ptr(c->http,8):NULL;
            void *session=context?cp210_ptr(context,244):NULL;
            if(!session || !cp_pair_is_encrypted(c->pair))continue;
            session_seen=1; flags|=1;
            int started=*((volatile uint8_t *)session+702)!=0;
            if(started)flags|=2;
            if(op->operation==5 && cp_peer_health_sample(&c->health,(uintptr_t)session,
                started,cp210_get(session,488),cp210_get(session,496),
                cp210_get(session,564),cp210_get(session,612),monotonic_ms())) {
                /* SDK fields are pinned: 488=data rx, 496=HTTP/screen
                 * activity, 564=accepted timing responses, 612=correlated
                 * responses rejected only for clock-sync RTT (>70 ms). The finalizer
                 * and ASI notification stay entirely native. */
                LOG_WARN(LOG_MODULE,"wireless peer deadline expired (%s); closing its control socket",
                         started?"silent 10s":"SETUP without RECORD 30s");
                (void)shutdown(c->fd,SHUT_RDWR);
            }
        }
        op->result=(int)(flags | (session_seen?4:0));
        pthread_mutex_unlock(&lock);return;
    }
    if(op->operation==2) {
        admission_closed=0;op->result=0;pthread_mutex_unlock(&lock);return;
    }
    if(op->operation==1)for(i=0;i<CONNECTIONS;++i) {
        void *context=connections[i].http?cp210_ptr(connections[i].http,8):NULL;
        /* A20r5: an authenticated control connection is not idle even while its
         * session pointer is briefly NULL (stream re-SETUP, log_A20 session 1). */
        if((context && cp210_ptr(context,244)) ||
           (connections[i].http && cp_pair_is_encrypted(connections[i].pair))) {
            op->result=1;pthread_mutex_unlock(&lock);return;
        }
    }
    admission_closed=1;
    pthread_mutex_unlock(&lock);
    if(op->operation==3) {
        void (*stop)(void)=(void (*)(void))dlsym(RTLD_NEXT,"AirTunesServer_StopAllConnections");
        if(stop){stop();op->result=0;}
    } else {
        void *(*string)(void *,const char *,unsigned)=(void *(*)(void *,const char *,unsigned))dlsym(RTLD_NEXT,"CFStringCreateWithCString");
        void (*release)(void *)=(void (*)(void *))dlsym(RTLD_NEXT,"CFRelease");
        int (*control)(void *,unsigned,void *,void *,void *,void *)=(int (*)(void *,unsigned,void *,void *,void *,void *))dlsym(RTLD_NEXT,"AirPlayReceiverServerControl");
        void *command=string?string(NULL,"stopServer",0x08000100):NULL;
        if(command && release && control)op->result=control(op->server,1,command,NULL,NULL,NULL);
        if(command && release)release(command);
    }
}

/* The bridge supplies its retained stock server. No 280 server offsets/API. */
HOOK_EXPORT int carplay_wireless_receiver_control(void *server,unsigned operation)
{
    struct receiver_operation op={server,operation,-1};
    void **actual=(void **)dlsym(RTLD_NEXT,"gAirPlayReceiverServer");
    void *queue=NULL;
    if(!actual || *actual!=server || !server || operation<1 || operation>5)return -1;
    pthread_mutex_lock(&lock);
    if(http_queue && queue_sync && queue_retain && queue_release) {
        queue=http_queue;queue_retain(queue);
    }
    pthread_mutex_unlock(&lock);
    if(!queue)return -1;
    queue_sync(queue,&op,receiver_on_queue);
    queue_release(queue);
    return op.result;
}

/* Same process C seam for receiver_bridge. ID and EdPK are deliberately
 * separate outputs. This is identity availability, not full receiver readiness. */
HOOK_EXPORT int carplay_wireless_copy_pairing_identity(char *id, size_t capacity, uint8_t pk[32])
{
    char value[CP_PAIR_ID_MAX + 1];
    int err;
    pthread_mutex_lock(&lock);
    err = enabled && store ? cp_pair_identity(store, value, pk) : ENOENT;
    if (!err && (!id || capacity <= strlen(value))) err = ENOSPC;
    if (!err) strcpy(id, value);
    pthread_mutex_unlock(&lock);
    return err;
}

static int wireless_open(void *http)
{
    size_t i;
    int err = kNoMemoryErr;
    pthread_mutex_lock(&lock);
    if (!enabled) { pthread_mutex_unlock(&lock); return kBadReferenceErr; }
    for (i = 0; i < CONNECTIONS; ++i) if (!connections[i].http) {
        err = cp_pair_connection_create(store, &connections[i].pair);
        if (!err) {
            connections[i].http = http;
            connections[i].fd = (int)cp210_get(http, CP210_CNX_FD);
            /* Pairing/control bodies have a bounded allocation before dispatch. */
            cp210_set(cp210_ptr(http, CP210_CNX_REQUEST), CP210_MSG_BODY_LIMIT, CP_PAIR_BODY_MAX);
        }
        break;
    }
    pthread_mutex_unlock(&lock);
    return err;
}

static void wireless_close(void *http)
{
    size_t i;
    int active = 0;
    pthread_mutex_lock(&lock);
    struct ctl_note open_note, closed_note;
    memset(&open_note, 0, sizeof(open_note));
    memset(&closed_note, 0, sizeof(closed_note));
    struct connection *c = find_connection(http, -1);
    if (c) {
        if (c->req.open) {
            uint64_t now = monotonic_ms();
            ctl_fill(&open_note, 3, &c->req, now > c->req.at ? now - c->req.at : 0);
            __sync_bool_compare_and_swap(&ctl_pending_at, c->req.at, 0);
        }
        if (c->req_count) { closed_note.kind = 5; closed_note.n = c->req_count; }
        cp_pair_connection_free(c->pair);
        memset(c, 0, sizeof(*c));
    }
    for (i = 0; i < CONNECTIONS; ++i) active |= connections[i].http != NULL;
    if (!active && !enabled) { cp_pair_store_close(store); store = NULL; }
    pthread_mutex_unlock(&lock);
    ctl_emit(&open_note);
    ctl_emit(&closed_note);
}

static int token(void *message, size_t ptr_offset, size_t length_offset, const char *value)
{
    size_t n = cp210_get(message, length_offset);
    return n == strlen(value) && !memcmp(cp210_ptr(message, ptr_offset), value, n);
}

static int respond(void *http, void *request, int status, const void *body, size_t length)
{
    typedef int (*init_fn)(void *, const char *, int, const char *);
    typedef int (*body_fn)(void *, const char *, const void *, size_t);
    typedef int (*field_fn)(void *, const char *, const char *, ...);
    typedef int (*scan_fn)(const void *, size_t, const char *, const char *, ...);
    typedef int (*send_fn)(void *);
    init_fn init = (init_fn)dlsym(RTLD_NEXT, "HTTPHeader_InitResponse");
    body_fn set_body = (body_fn)dlsym(RTLD_NEXT, "HTTPMessageSetBody");
    field_fn field = (field_fn)dlsym(RTLD_NEXT, "HTTPHeader_SetField");
    scan_fn scan = (scan_fn)dlsym(RTLD_NEXT, "HTTPScanFHeaderValue");
    send_fn send_response = (send_fn)dlsym(RTLD_NEXT, "HTTPConnectionSendResponse");
    void *response = cp210_ptr(http, CP210_CNX_RESPONSE);
    uint8_t *header = (uint8_t *)response + CP210_MSG_HEADER;
    unsigned int seq;
    int err;
    if (!init || !set_body || !field || !scan || !send_response) return kBadReferenceErr;
    err = init(header, "HTTP/1.1", status, NULL);
    if (!err) err = set_body(response, "application/pairing+tlv8", body, length);
    if (!err) err = field(header, "Server", "%s", "AirTunes/210.81");
    if (!err && scan((uint8_t *)request + CP210_MSG_HEADER,
                     cp210_get(request, CP210_MSG_HEADER_LENGTH), "CSeq", "%u", &seq) == 1)
        err = field(header, "CSeq", "%u", seq);
    return err ? err : send_response(http);
}

static int wireless_request(void *http, void *message, int *result)
{
    typedef int (*scan_fn)(const void *, size_t, const char *, const char *, ...);
    uint8_t *output = NULL;
    size_t length = 0;
    int verify, setup, done = 0, type = 0, err, status;
    pthread_mutex_lock(&lock);
    struct connection *c = find_connection(http, -1);
    if (!c) { pthread_mutex_unlock(&lock); return 0; }
    c->record_pending_session = NULL;
    c->record_pending_state = 0;
    verify = token(message, CP210_MSG_PATH_PTR, CP210_MSG_PATH_LENGTH, "/pair-verify");
    setup = token(message, CP210_MSG_PATH_PTR, CP210_MSG_PATH_LENGTH, "/pair-setup");
    if (!verify && !setup) {
        if (token(message, CP210_MSG_METHOD_PTR, CP210_MSG_METHOD_LENGTH, "SETUP")) {
            if(admission_closed) {
                *result=respond(http,message,503,NULL,0);
                pthread_mutex_unlock(&lock);return 1;
            }
            if (!cp_pair_is_encrypted(c->pair)) {
                *result = respond(http, message, 403, NULL, 0);
                pthread_mutex_unlock(&lock);
                return 1;
            }
            int media_err = cp_media_enabled() ? cp_media_normalize_setup(message) : kUnsupportedErr;
            if (!media_err) { pthread_mutex_unlock(&lock); return 0; }
            *result = respond(http, message, 461, NULL, 0);
            pthread_mutex_unlock(&lock);
            return 1;
        }
        if (token(message, CP210_MSG_METHOD_PTR, CP210_MSG_METHOD_LENGTH, "RECORD") &&
            cp_pair_is_encrypted(c->pair)) {
            void *context = cp210_ptr(http, 8);
            void *session = context ? cp210_ptr(context, 244) : NULL;
            if (session) {
                c->record_pending_session = session;
                c->record_pending_state = 1;
            }
            pthread_mutex_unlock(&lock);
            return 0;
        }
        if (cp_pair_is_encrypted(c->pair)) {
            /* Buffered media playback control (type 103). Answered here only
             * for a session that negotiated the feature; otherwise stock. */
            void *context = cp210_ptr(http, 8);
            void *session = context ? cp210_ptr(context, 244) : NULL;
            pthread_mutex_unlock(&lock);
            return session && cp_spatial103_request ? cp_spatial103_request(http, message, session, result) : 0;
        }
        pthread_mutex_unlock(&lock);
        return 0;
    }
    scan_fn scan = (scan_fn)dlsym(RTLD_NEXT, "HTTPScanFHeaderValue");
    if (!token(message, CP210_MSG_METHOD_PTR, CP210_MSG_METHOD_LENGTH, "POST")) status = 405;
    else if (!scan || scan((uint8_t *)message + CP210_MSG_HEADER,
                           cp210_get(message, CP210_MSG_HEADER_LENGTH), "X-Apple-HKP", "%d", &type) != 1) status = 403;
    else if (c->commit_pending || cp_pair_is_encrypted(c->pair) ||
             cp210_get(message, CP210_MSG_EXTRA_LENGTH)) status = 400;
    else {
        err = cp_pair_exchange(c->pair, verify, cp210_ptr(message, CP210_MSG_BODY_PTR),
                               cp210_get(message, CP210_MSG_BODY_OFFSET), &output, &length, &done);
        if (err) LOG_WARN(LOG_MODULE, "pairing exchange failed verify=%d status=%d%s", verify, err, ap_status(err));
        status = err ? 400 : 200;
        if (!err && verify && done) c->commit_pending = 1;
    }
    *result = respond(http, message, status, output, length);
    if (*result) c->commit_pending = 0;
    free(output);
    pthread_mutex_unlock(&lock);
    return 1;
}

static int wireless_read(int fd, void *message, int *result)
{
    int handled = 0;
    struct ctl_note note;
    memset(&note, 0, sizeof(note));
    pthread_mutex_lock(&lock);
    struct connection *c = find_connection(NULL, fd);
    if (c && cp_pair_is_encrypted(c->pair)) {
        *result = cp210_read_message(c->pair, message);
        handled = 1;
        if (*result == 0) {
            uint64_t now = monotonic_ms() | 1;
            if (c->req.open) ctl_fill(&note, 1, &c->req, now > c->req.at ? now - c->req.at : 0);
            c->req.n = ++c->req_count;
            ctl_copy(c->req.method, sizeof(c->req.method), cp210_ptr(message, CP210_MSG_METHOD_PTR),
                     cp210_get(message, CP210_MSG_METHOD_LENGTH), 0);
            ctl_copy(c->req.path, sizeof(c->req.path), cp210_ptr(message, CP210_MSG_PATH_PTR),
                     cp210_get(message, CP210_MSG_PATH_LENGTH), 1);
            c->req.at = now; c->req.open = 1; c->req.warned = 0;
            if (!__sync_lock_test_and_set(&ctl_spin, 1)) {
                ctl_current = c->req;
                __sync_lock_release(&ctl_spin);
            }
            __sync_lock_test_and_set(&ctl_watch_stage, 0);
            __sync_lock_test_and_set(&ctl_pending_at, now);
        }
    }
    pthread_mutex_unlock(&lock);
    ctl_emit(&note);
    return handled ? 1 : cp_media_event_read(fd, message, result);
}

static int response_status_ok(struct iovec *const *vectors, const int *count)
{
    if (!vectors || !*vectors || !count || *count <= 0) return 0;
    const char *p = (const char *)(*vectors)[0].iov_base;
    size_t n = (*vectors)[0].iov_len;
    if (!p || n < 12) return 0;
    if (memcmp(p, "RTSP/", 5) != 0 && memcmp(p, "HTTP/", 5) != 0) return 0;
    size_t line_end = 0;
    while (line_end < n && p[line_end] != '\r' && p[line_end] != '\n') ++line_end;
    const char *sp = (const char *)memchr(p, ' ', line_end);
    if (!sp || (size_t)(sp - p) + 4 > line_end) return 0;
    return sp[1] == '2' && sp[2] == '0' && sp[3] == '0' &&
           ((size_t)(sp - p) + 4 == line_end || sp[4] == ' ');
}

static int wireless_write(int fd, struct iovec **vectors, int *count, int *result)
{
    int handled = 0;
    void *record_session = NULL;
    struct ctl_note note;
    memset(&note, 0, sizeof(note));
    pthread_mutex_lock(&lock);
    struct connection *c = find_connection(NULL, fd);
    if (c && cp_pair_is_encrypted(c->pair)) {
        int status = c->req.open ? response_status(vectors, count) : -1;
        if (c->record_pending_session && c->record_pending_state == 1) {
            if (response_status_ok(vectors, count)) {
                c->record_pending_state = 2;
            } else {
                c->record_pending_session = NULL;
                c->record_pending_state = 0;
            }
        }
        *result = cp_pair_writev(c->pair, vectors, count);
        handled = 1;
        if (status > 0) {
            uint64_t now = monotonic_ms(), ms = now > c->req.at ? now - c->req.at : 0;
            if (c->req.n <= CTL_LOG_FIRST || ms >= 500 || status < 200 || status >= 300 ||
                c->req.warned || __sync_fetch_and_add(&ctl_warned_at, 0) == c->req.at || (*result && *result != EWOULDBLOCK && *result != EAGAIN)) {
                ctl_fill(&note, 2, &c->req, ms);
                note.status = *result && *result != EWOULDBLOCK && *result != EAGAIN ? -*result : status;
            }
            c->req.open = 0;
            __sync_bool_compare_and_swap(&ctl_pending_at, c->req.at, 0);
        }
        if (c->record_pending_session && c->record_pending_state == 2) {
            if (*result == 0) {
                record_session = c->record_pending_session;
                c->record_pending_session = NULL;
                c->record_pending_state = 0;
            } else if (*result != EWOULDBLOCK && *result != EAGAIN) {
                c->record_pending_session = NULL;
                c->record_pending_state = 0;
            }
        }
    }
    pthread_mutex_unlock(&lock);
    ctl_emit(&note);
    if (record_session) cp_iap_channel_on_record(record_session);
    return handled ? 1 : cp_media_event_write(fd, vectors, count, result);
}

static int wireless_write_done(int fd, int result)
{
    pthread_mutex_lock(&lock);
    struct connection *c = find_connection(NULL, fd);
    if (c && c->commit_pending && result == 0) {
        c->commit_pending = 0;
        result = cp_pair_commit(c->pair, fd);
    }
    pthread_mutex_unlock(&lock);
    return result;
}

static void wireless_shutdown(void)
{
    size_t i;
    int active = 0;
    cp_iap_channel_shutdown();
    pthread_mutex_lock(&lock);
    enabled = 0;
    for (i = 0; i < CONNECTIONS; ++i) if (connections[i].http) {
        shutdown(connections[i].fd, SHUT_RDWR);
        active = 1;
    }
    /* Leave live contexts until the stock finalizer relinquishes each fd. */
    if (!active) { cp_pair_store_close(store); store = NULL; }
    pthread_mutex_unlock(&lock);
}

static void wireless_setup(hook_setup_ctx_t *setup)
{
    unsigned i;
    if (setup->result || !cp_dio_owner_is_wireless() || !cp_media_enabled()) return;
    pthread_mutex_lock(&lock);
    /* Never normalize a paired SETUP and then silently run legacy media if
     * the guarded stock context cannot be associated with its verifier. */
    setup->result = kStateErr;
    for (i = 0; i < CONNECTIONS; ++i) {
        struct connection *c = &connections[i];
        void *context = c->http ? cp210_ptr(c->http, 8) : NULL;
        if (context && cp210_ptr(context, 244) == setup->session && cp_pair_is_encrypted(c->pair)) {
            setup->result = cp_media_prepare(c->http, setup->session, setup->request, c->pair);
            break;
        }
    }
    pthread_mutex_unlock(&lock);
}

static void wireless_setup_response(hook_setup_ctx_t *setup)
{
    cp_media_setup_response(setup);
    cp_iap_channel_on_setup_response(setup);
    if (cp_spatial103_setup_response) cp_spatial103_setup_response(setup);
}

static void wireless_teardown_request(void *session, void *request, int reason)
{
    cp_iap_channel_teardown(session, request);
    if (cp_spatial103_teardown) cp_spatial103_teardown(session, request);
    cp_media_teardown_request(session, request, reason);
}

static void wireless_teardown_final(void *session, void *request, int reason)
{
    if (!request) cp_iap_channel_teardown(session, NULL);
    cp_media_teardown(session, request, reason);
}

const hook_module_def_t wireless_module_def = {
    .name = "wireless", .priority = HOOK_PRIORITY_FIRST,
    .on_init = wireless_init, .on_shutdown = wireless_shutdown,
    .airplay = { .on_setup_request = wireless_setup,
                 .on_server_info_final = cp_advertisement_info,
                 .on_setup_response = wireless_setup_response,
                 .on_control = cp_iap_channel_on_control,
                 .on_teardown = wireless_teardown_request,
                 .on_teardown_final = wireless_teardown_final },
    .http = { .on_open = wireless_open, .on_close = wireless_close,
              .on_close_final = cp_media_forget,
              .on_request = wireless_request, .on_read = wireless_read,
              .on_write = wireless_write, .on_write_done = wireless_write_done }
};
