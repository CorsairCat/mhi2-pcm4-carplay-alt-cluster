/* spatial103.c - buffered media stream (type 103) receiver for PCM4.
 *
 * The stock 210.81 receiver has no type-103 support, so this file supplies
 * all of it: the offer in /info, the feature token and the stream answer in
 * SETUP, the TCP receiver, the playback control requests, decoding and the
 * PCM output on the entertainment device. Rules without I/O are in
 * spatial103_core.h; see docs/SPATIAL_AUDIO_103.md.
 *
 * Off by default. Nothing here acts unless
 *   - /mnt/persist/pcm4-wireless/spatial-audio.enabled exists (settings
 *     switch, read when a session's /info is built), and
 *   - region.conf carries spatial_audio=on and the loaded receiver library
 *     has the verified instruction words (MU1476).
 * With either missing, /info, SETUP and the control requests are left exactly
 * as without this file.
 *
 * The APAC decoder is not part of this file or repository: an optional
 * library is loaded with dlopen. Without it the offer is AAC-LC stereo only.
 * 0.8.6: 5.1 (APAC) is offered only when /tmp/pcm4-amplifier names a BOSE
 * or Burmester surround amplifier (19, 23); any other amplifier, or none
 * read, gets buffered AAC-LC stereo and the library is not loaded.
 *
 * Realtime audio (type 100/102), calls, Siri and the alternate stream are
 * never touched: the device handle used here is our own, it is opened only
 * while no stock main stream exists, and closed before one is prepared. */
#include "spatial103.h"
#include "spatial103_core.h"
#include "wireless_hook.h"
#include "stock210_abi.h"
#include "nvmedia_aac.h"
#include "../audio/buffered_wireless.h"
#include "../audio/apap_crypto.h"
#include "../audio/apap_lifecycle.h"
#include "../audio/apac_bridge.h"
#include "../audio/media_route.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
DEFINE_LOG_MODULE(SPATIAL);

#define SWITCH_FILE   "/mnt/persist/pcm4-wireless/spatial-audio.enabled"
#define REGION_FILE   "/mnt/app/root/pcm4-wireless/region.conf"
#define CODEC_FILE    "/mnt/app/root/pcm4-wireless/libcarplay_apac.so"
#define AMP_FILE      "/tmp/pcm4-amplifier"  /* HMI add-on, DSISound amplifier type */
#define DEVICE_NAME   "MPL5"
#define DATA_PORT     6032               /* open in pcm4ac-firewall.rules */
#define FRAME_MAX     (256u * 1024u)
#define PERIOD_MAX    8192u
#define STAGE_FRAMES  (PERIOD_MAX + CP103_FRAMES)
#define LEAD_MAX      (CP103_RATE / 2u)  /* never more than 0.5 s ahead of the clock */
#define DIO_TYPE_CB   "_ZN3dio11CDIOManager19s_audioTypeCallbackEiPv"
#define DIO_DOWN_CB   "_ZN3dio11CDIOManager23s_audioTornDownCallbackEPv"

static void note(const char *fmt, ...)
{
    va_list args;
    fprintf(stderr, "[dio-spatial] pid=%ld ", (long)getpid());
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}

static uint64_t now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static void nap_ms(unsigned ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

/* ---- stock symbols ----------------------------------------------------- */
typedef struct { uint32_t secs, reserved; uint64_t frac; } air_time;
static struct {
    void *(*string)(void *, const char *, unsigned);
    void (*release)(const void *);
    void *(*get)(const void *, const void *);
    unsigned char (*equal)(const void *, const void *);
    uint32_t (*type)(const void *), (*dict_type)(void), (*array_type)(void), (*data_type)(void);
    int64_t (*integer)(const void *, const void *, int *);
    void (*set_integer)(void *, const void *, int64_t);
    void (*set_value)(void *, const void *, const void *);
    long (*count)(const void *);
    void *(*at)(const void *, long);
    void *(*dict)(void *, long, const void *, const void *);
    void *(*array)(void *, long, const void *);
    void (*append)(void *, const void *);
    void *(*number)(int64_t);
    void *(*parse)(const void *, size_t, uint32_t, uint32_t, int *);
    void *(*serialize)(void *, const void *, long, long, void **);
    const uint8_t *(*bytes)(const void *);
    long (*length)(const void *);
    int (*cstring)(const void *, char *, long, unsigned);
    void *keys, *values, *arr_cb;
    int (*http_init)(void *, int);
    int (*http_simple)(void *, int, const char *, const void *, size_t);
    int (*http_send)(void *);
    int (*socket_open)(int, int, int, int, int *, int, int *);
    uint64_t (*up_ticks)(void);
    uint64_t (*ms_to_ticks)(uint64_t);
    void (*clock_near)(void *, air_time *, uint64_t);
    int (*prepare)(void *);
    void (*stop)(void *, unsigned char);
    int ready;
} st;
static pthread_once_t st_once = PTHREAD_ONCE_INIT;
static void st_resolve(void)
{
#define R(member, name) *(void **)(&st.member) = dlsym(RTLD_NEXT, name); if (!st.member) return
    R(string, "CFStringCreateWithCString"); R(release, "CFRelease");
    R(get, "CFDictionaryGetValue"); R(equal, "CFEqual"); R(type, "CFGetTypeID");
    R(dict_type, "CFDictionaryGetTypeID"); R(array_type, "CFArrayGetTypeID");
    R(data_type, "CFDataGetTypeID");
    R(integer, "CFDictionaryGetInt64"); R(set_integer, "CFDictionarySetInt64");
    R(set_value, "CFDictionarySetValue");
    R(count, "CFArrayGetCount"); R(at, "CFArrayGetValueAtIndex");
    R(dict, "CFDictionaryCreateMutable"); R(array, "CFArrayCreateMutable");
    R(append, "CFArrayAppendValue"); R(number, "CFNumberCreateInt64");
    R(parse, "CFCreateWithPlistBytes"); R(serialize, "CFPropertyListCreateData");
    R(bytes, "CFDataGetBytePtr"); R(length, "CFDataGetLength");
    R(cstring, "CFStringGetCString");
    R(keys, "kCFLDictionaryKeyCallBacksCFLTypes"); R(values, "kCFLDictionaryValueCallBacksCFLTypes");
    R(arr_cb, "kCFLArrayCallBacksCFLTypes");
    R(http_init, "HTTPConnectionInitResponse"); R(http_simple, "HTTPConnectionSendSimpleResponse");
    R(http_send, "HTTPConnectionSendResponse");
    R(socket_open, "ServerSocketOpen");
    R(up_ticks, "UpTicks"); R(ms_to_ticks, "MillisecondsToUpTicks");
    R(clock_near, "AirTunesClock_GetSynchronizedTimeNearUpTicks");
    R(prepare, "AudioStreamPrepare"); R(stop, "AudioStreamStop");
#undef R
    st.ready = 1;
}
static int st_ok(void) { pthread_once(&st_once, st_resolve); return st.ready; }

/* 0.8.6: the CF true singleton for mainBufferedInfo["DCXEnabled"]. libairplay
 * exports kCFLBooleanTrue as a pointer to it (as Apple's kCFBooleanTrue), so
 * dereference once. Optional: without it the label stays "Spatial Audio". */
static const void *cf_true(void)
{
    static const void *value;
    static int done;
    if (!done) {
        const void *const *p = (const void *const *)dlsym(RTLD_DEFAULT, "kCFLBooleanTrue");
        if (!p) p = (const void *const *)dlsym(RTLD_DEFAULT, "kCFBooleanTrue");
        value = p ? *p : NULL;
        done = 1;
    }
    return value;
}

static void *K(const char *s) { return st.string(NULL, s, 0x08000100); }
static void *d_get(const void *dict, const char *name)
{
    void *k, *v;
    if (!dict || st.type(dict) != st.dict_type()) return NULL;
    k = K(name); v = k ? st.get(dict, k) : NULL;
    if (k) st.release(k);
    return v;
}
static int d_int(const void *dict, const char *name, int64_t *out)
{
    void *k; int err = 0; int64_t v;
    if (!dict || st.type(dict) != st.dict_type()) return 0;
    k = K(name);
    if (!k) return 0;
    if (!st.get(dict, k)) { st.release(k); return 0; }
    v = st.integer(dict, k, &err);
    st.release(k);
    if (err) return 0;
    *out = v;
    return 1;
}
static int d_set(void *dict, const char *name, int64_t v)
{
    void *k = K(name);
    if (!k) return -1;
    st.set_integer(dict, k, v);
    st.release(k);
    return 0;
}
static int d_put(void *dict, const char *name, const void *value)
{
    void *k = K(name);
    if (!k) return -1;
    st.set_value(dict, k, value);
    st.release(k);
    return 0;
}
static void *streams_of(const void *dict)
{ void *a = d_get(dict, "streams"); return a && st.type(a) == st.array_type() ? a : NULL; }
static void *find_stream(const void *dict, int type)
{
    void *a = streams_of(dict);
    long i, n = a ? st.count(a) : 0;
    for (i = 0; i < n; ++i) {
        void *d = st.at(a, i); int64_t t = 0;
        if (d && d_int(d, "type", &t) && t == type) return d;
    }
    return NULL;
}
static int array_has(const void *array, const char *text)
{
    void *want; long i, n; int found = 0;
    if (!array || st.type(array) != st.array_type()) return 0;
    want = K(text);
    if (!want) return 0;
    for (n = st.count(array), i = 0; i < n && !found; ++i) {
        void *e = st.at(array, i);
        found = e && st.equal(e, want);
    }
    st.release(want);
    return found;
}

/* ---- gate -------------------------------------------------------------- */
static pthread_once_t profile_once = PTHREAD_ONCE_INIT;
static int profile_ok;
static void profile_check(void)
{
    Dl_info info;
    char text[4096];
    const char *path = getenv("CP_SPATIAL_REGION_CONF");
    int fd; ssize_t n;
    if (!st_ok() || sizeof(void *) != 4) return;
#ifdef CP103_HOST_TEST
    /* Host test build: no stock library to fingerprint; the region switch and
     * everything after it are the real code. */
    path = getenv("CP_SPATIAL_REGION_CONF");
    if (path && (fd = open(path, O_RDONLY)) >= 0) {
        n = read(fd, text, sizeof(text));
        close(fd);
        profile_ok = n > 0 && cp103_region_allows(text, (size_t)n);
    }
    return;
#endif
    fd = open(path ? path : REGION_FILE, O_RDONLY);
    if (fd < 0) return;
    n = read(fd, text, sizeof(text));
    close(fd);
    if (n <= 0 || !cp103_region_allows(text, (size_t)n)) return;
    if (!dladdr((void *)st.prepare, &info) || !info.dli_fbase) return;
    if (!cp103_fingerprint_ok((const uint8_t *)info.dli_fbase,
                              (size_t)((uintptr_t)st.prepare - (uintptr_t)info.dli_fbase))) {
        note("profile: region allows spatial audio but the receiver library is not the verified image; off");
        return;
    }
    if (!dlsym(RTLD_DEFAULT, DIO_TYPE_CB) || !dlsym(RTLD_DEFAULT, DIO_DOWN_CB)) {
        note("profile: audio route callbacks missing; off");
        return;
    }
    profile_ok = 1;
}
static int profile(void) { pthread_once(&profile_once, profile_check); return profile_ok; }

/* Read at every session's /info: -1 when the HMI has not written it. */
static int amplifier(void)
{
    const char *path = getenv("CP_SPATIAL_AMP_FILE");
    char text[16]; ssize_t n; int fd = open(path ? path : AMP_FILE, O_RDONLY);
    if (fd < 0) return -1;
    n = read(fd, text, sizeof(text));
    close(fd);
    return n > 0 ? cp103_amplifier_parse(text, (size_t)n) : -1;
}

static int switch_on(void)
{
    const char *path = getenv("CP_SPATIAL_SWITCH_FILE");
    return access(path ? path : SWITCH_FILE, F_OK) == 0;
}

/* Optional APAC decoder library. Only a successful load is remembered. */
static pthread_mutex_t codec_lock = PTHREAD_MUTEX_INITIALIZER;
static spa_apac_codec_api_t codec_api;
static int codec_ready;
static const spa_apac_codec_api_t *apac_api(void)
{
    typedef int (*get_api_fn)(uint32_t, spa_apac_codec_api_t *, size_t);
    const char *path = getenv("CP_SPATIAL_CODEC_LIB");
    void *lib; get_api_fn get;
    pthread_mutex_lock(&codec_lock);
    if (!codec_ready && (lib = dlopen(path ? path : CODEC_FILE, RTLD_NOW | RTLD_LOCAL)) != NULL) {
        spa_apac_codec_api_t api;
        memset(&api, 0, sizeof(api));
        get = (get_api_fn)dlsym(lib, "spa_apac_codec_get_api");
        if (get && get(SPA_APAC_CODEC_ABI_VERSION, &api, sizeof(api)) == SPA_APAC_OK &&
            api.structSize == sizeof(api) && api.abiVersion == SPA_APAC_CODEC_ABI_VERSION &&
            api.create && api.decodeF32 && api.reset && api.destroy && api.getInfo) {
            codec_api = api;
            codec_ready = 1;      /* stays loaded for the life of dio_manager */
        } else {
            note("decoder library rejected (interface version); stereo only");
            dlclose(lib);
        }
    }
    pthread_mutex_unlock(&codec_lock);
    return codec_ready ? &codec_api : NULL;
}

static int aac_ok(void)
{
    static int state;    /* 0 untried, 1 ok, -1 no */
    if (!state) {
        cp_nvaac *d = cp_nvaac_create(CP103_RATE, 2);
        state = d ? 1 : -1;
        cp_nvaac_destroy(d);
    }
    return state > 0;
}

/* ---- device ------------------------------------------------------------ */
static struct {
    int (*open)(void **, const char *);
    int (*close)(void *);
    int (*set_info)(void *, const uint32_t *);
    int (*info)(void *, void *);
    int (*meta)(void *, const void *, void *);
    int (*write)(void *, const void *, uint32_t, void *, int);
    void (*type_cb)(int, void *);
    void (*down_cb)(void *);
    int ready;
} nv;
static pthread_once_t nv_once = PTHREAD_ONCE_INIT;
static void nv_resolve(void)
{
#define R(member, name) *(void **)(&nv.member) = dlsym(RTLD_DEFAULT, name); if (!nv.member) return
    R(open, "nvaudio_pcm_open"); R(close, "nvaudio_pcm_close");
    R(set_info, "nvaudio_set_pcm_info"); R(info, "nvaudio_pcm_info");
    R(meta, "nvaudio_create_metadata"); R(write, "nvaudio_pcm_write");
    R(type_cb, DIO_TYPE_CB); R(down_cb, DIO_DOWN_CB);
#undef R
    nv.ready = 1;
}

struct sink {
    void *handle;
    unsigned channels, period;          /* frames per device period */
    uint8_t header[8];
    int16_t stage[STAGE_FRAMES * 6];
    unsigned staged;                    /* frames */
    uint64_t written, since_ns;         /* frames since the pacing origin */
};

static void sink_close(struct sink *s)
{
    if (s->handle) { nv.close(s->handle); s->handle = NULL; }
    s->staged = 0; s->written = 0; s->since_ns = 0;
}

static int sink_open(struct sink *s, unsigned channels)
{
    uint32_t info[16], want[3] = { CP103_RATE, 2, channels };
    uint8_t meta[20];
    void *h = NULL;
    int err;
    pthread_once(&nv_once, nv_resolve);
    if (!nv.ready) return -1;
    err = nv.open(&h, DEVICE_NAME);
    if (err || !h) return err ? err : -1;
    memset(info, 0, sizeof(info));
    err = nv.info(h, info);
    if (!err && (info[4] != CP103_RATE || info[1] != 2 || info[2] != channels)) {
        err = nv.set_info(h, want);
        memset(info, 0, sizeof(info));
        if (!err) err = nv.info(h, info);
    }
    if (!err && (info[4] != CP103_RATE || info[1] != 2 || info[2] != channels ||
                 !info[0] || info[0] > PERIOD_MAX)) err = -2;
    memset(s->header, 0, sizeof(s->header));
    if (!err && ((const uint8_t *)info)[20]) {
        uint32_t rate = CP103_RATE, bits = CP103_RATE * channels * 16u;
        memset(meta, 0, sizeof(meta));
        meta[1] = channels == 6 ? CP103_MASK_5_1 : CP103_MASK_STEREO;
        meta[3] = 1; meta[4] = 16; meta[5] = 16;
        memcpy(meta + 8, &rate, 4); memcpy(meta + 16, &bits, 4);
        err = nv.meta(h, meta, s->header);
    }
    if (err) { nv.close(h); return err; }
    s->handle = h; s->channels = channels; s->period = info[0];
    s->staged = 0; s->written = 0; s->since_ns = now_ns();
    return 0;
}

/* ---- state ------------------------------------------------------------- */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static struct {
    /* offer decided for the session whose /info was built last */
    void *offer_session; int offer_valid; cp103_offer offer; char offer_log[128];
    /* control SETUP negotiated the feature for this session */
    void *contract_session;
    /* media SETUP descriptor accepted before stock ran */
    struct { void *session; int valid; uint8_t key[SPA_APAP_KEY_SIZE]; int64_t index, dynamic_id; } pending;
    /* running receiver */
    void *session; uint32_t generation; int running, stop;
    uint8_t key[SPA_APAP_KEY_SIZE]; int64_t index;
    int listen_fd, client_fd;
    pthread_t rx, play; int rx_on, play_on;
    spa_apap_lifecycle_t life; int life_on;
    int64_t rate; cp103_time anchor; cp103_net_time net;
    unsigned flushes;                   /* bumped by every flush */
    cp103_commit commit;
    int sink_open, six_refused;
    uint64_t packets, bad_auth, bad_decode, dropped, write_errors, underruns;
} g = { .listen_fd = -1, .client_fd = -1 };

/* Stock main streams and our claim. Never held across Prepare/Stop. */
static pthread_mutex_t route_lock = PTHREAD_MUTEX_INITIALIZER;
static spa_media_route_t route;

static cp103_offer current_offer(void *session)
{
    cp103_offer o;
    char text[32], amp_text[12], line[128];
    int sw = switch_on(), pr = profile(), aac = 0, apac = 0, amp = -1, surround = 0;
    if (sw && pr) {
        amp = amplifier(); surround = cp103_surround_amplifier(amp);
        aac = aac_ok(); apac = aac && surround && apac_api() != NULL;
    }
    o = cp103_make_offer(sw, pr, aac, apac);
    if (amp < 0) snprintf(amp_text, sizeof(amp_text), "%s", (sw && pr) ? "none" : "-");
    else snprintf(amp_text, sizeof(amp_text), "%d", amp);
    snprintf(line, sizeof(line), "switch=%s profile=%s amp=%s decoder=%s aac=%s offer=%s",
             sw ? "on" : "off", pr ? "ok" : "off", amp_text,
             !(sw && pr) ? "-" : !surround ? "unused" : apac ? "ok" : "missing",
             !(sw && pr) ? "-" : aac ? "ok" : "missing",
             cp103_offer_text(&o, text, sizeof(text)));
    pthread_mutex_lock(&lock);
    if (g.offer_session != session || !g.offer_valid || strcmp(g.offer_log, line)) {
        /* One line per session (and per change): the switch and the offer. */
        note("session start: %s", line);
        LOG_WARN(LOG_MODULE, "session start: %s", line);
        memcpy(g.offer_log, line, sizeof(g.offer_log));
    }
    g.offer_session = session; g.offer_valid = 1; g.offer = o;
    pthread_mutex_unlock(&lock);
    return o;
}

static cp103_offer session_offer(void *session)
{
    cp103_offer o;
    int have;
    pthread_mutex_lock(&lock);
    have = g.offer_valid && g.offer_session == session;
    o = g.offer;
    pthread_mutex_unlock(&lock);
    return have ? o : current_offer(session);
}

/* ---- /info ------------------------------------------------------------- */
int cp_spatial103_info(void *session, void *info)
{
    cp103_offer o;
    void *audio, *entry, *ext;
    int i, contract, ok = 0;
    if (!st_ok() || !info) return 0;
    o = current_offer(session);
    if (!o.count) return 0;             /* nothing added: /info stays as it was */
    audio = d_get(info, "audioFormats");
    if (!audio || st.type(audio) != st.array_type()) return 0;
    entry = st.dict(NULL, 0, st.keys, st.values);
    ext = st.array(NULL, 0, st.arr_cb);
    if (entry && ext) {
        void *at = K("media");
        ok = at != NULL;
        for (i = 0; i < o.count && ok; ++i) {
            void *n = st.number(o.index[i]);
            if (n) { st.append(ext, n); st.release(n); } else ok = 0;
        }
        if (ok) ok = !d_set(entry, "type", CP103_STREAM_TYPE) && !d_put(entry, "audioType", at) &&
                     !d_set(entry, "audioOutputFormats", CP103_LEGACY_MASK) &&
                     !d_put(entry, "audioOutputFormatsExtended", ext);
        if (ok) st.append(audio, entry);
        if (at) st.release(at);
    }
    if (ext) st.release(ext);
    if (entry) st.release(entry);
    if (!ok) return 0;
    pthread_mutex_lock(&lock);
    contract = session && g.contract_session == session;
    pthread_mutex_unlock(&lock);
    if (contract) {
        /* The phone checks the negotiated feature against /info. 0.8.6: with
         * APAC offered, DCXEnabled=true: without it iOS labels every
         * multichannel item "Spatial Audio"; with it "Dolby Atmos" (5.1.2) or
         * "Dolby Audio" (5.1), so the label shows what is playing. It changes
         * only the label, not the stream (upstream's note on AirPlaySender). */
        void *mbi = st.dict(NULL, 0, st.keys, st.values);
        const void *yes = cp103_offer_has_apac(&o) ? cf_true() : NULL;
        if (mbi) {
            if (yes) d_put(mbi, "DCXEnabled", yes);
            d_put(info, "mainBufferedInfo", mbi);
            st.release(mbi);
        }
    }
    return 1;
}

/* ---- media SETUP, before stock ----------------------------------------- */
int spa_buffered_wireless_validate(void *session, const void *desc)
{
    cp103_descriptor d;
    cp103_offer o;
    char audio_type[32];
    void *v;
    uint8_t key[SPA_APAP_KEY_SIZE];
    int err;
    if (!st_ok()) return kUnsupportedErr;
    o = session_offer(session);
    if (!o.count) return kUnsupportedErr;
    memset(&d, 0, sizeof(d));
    d.have_index = d_int(desc, "audioFormatIndex", &d.index);
    d.have_apap = d_int(desc, "packetFormatAPAP", &d.apap);
    d.have_spf = d_int(desc, "spf", &d.spf);
    d.have_is_media = d_get(desc, "isMedia") != NULL;
    if (d.have_is_media && !d_int(desc, "isMedia", &d.is_media)) d.is_media = 0;
    d.have_audio_format = d_int(desc, "audioFormat", &d.audio_format);
    v = d_get(desc, "audioType");
    audio_type[0] = 0;
    if (v && st.cstring(v, audio_type, sizeof(audio_type), 0x08000100)) d.audio_type = audio_type;
    v = d_get(desc, "shk");
    if (v && st.type(v) == st.data_type() && st.length(v) == (long)SPA_APAP_KEY_SIZE && st.bytes(v)) {
        memcpy(key, st.bytes(v), sizeof(key));
        d.have_key = 1;
    }
    err = cp103_validate(&d, &o);
    if (err) {
        LOG_WARN(LOG_MODULE, "SETUP type 103 refused reason=%d index=%lld", err, (long long)d.index);
        memset(key, 0, sizeof(key));
        return kUnsupportedErr;
    }
    pthread_mutex_lock(&lock);
    g.pending.session = session; g.pending.valid = 1; g.pending.index = d.index;
    memcpy(g.pending.key, key, sizeof(key));
    g.pending.dynamic_id = 0;
    (void)d_int(desc, "supportsDynamicStreamID", &g.pending.dynamic_id);
    pthread_mutex_unlock(&lock);
    memset(key, 0, sizeof(key));
    return 0;
}

/* ---- route ------------------------------------------------------------- */
static int route_claim(void)
{
    int ok;
    pthread_once(&nv_once, nv_resolve);
    if (!nv.ready) return 0;
    pthread_mutex_lock(&route_lock);
    ok = spa_media_route_can_request(&route, now_ns());
    if (ok && !route.hook_owned) {
        route.hook_owned = 1;
        nv.type_cb(1, NULL);            /* media */
    }
    pthread_mutex_unlock(&route_lock);
    return ok;
}

static void route_release(void)
{
    pthread_mutex_lock(&route_lock);
    if (spa_media_route_take_release(&route) && nv.ready) nv.down_cb(NULL);
    pthread_mutex_unlock(&route_lock);
}

static int route_blocked(void)
{
    int blocked;
    pthread_mutex_lock(&route_lock);
    blocked = !spa_media_route_can_request(&route, now_ns());
    pthread_mutex_unlock(&route_lock);
    return blocked;
}

static int stock_main(const void *stream, int32_t *audio_type)
{
    int32_t type;
    if (!stream || !profile()) return 0;
    memcpy(&type, (const uint8_t *)stream + CP103_STREAM_TYPE_OFFSET, sizeof(type));
    if (type != 100 && type != 102) return 0;   /* main, and realtime media: same device */
    memcpy(audio_type, (const uint8_t *)stream + CP103_STREAM_AUDIO_OFFSET, sizeof(*audio_type));
    return 1;
}

/* A stock main stream (call, Siri, alert or realtime media) always wins: it
 * is registered before stock prepares it, and our device handle is closed
 * first. Pure pass-through on every unverified profile. */
HOOK_EXPORT int AudioStreamPrepare(void *stream)
{
    int32_t audio_type = 0;
    int main_audio, added = 0, result;
    if (!st_ok()) {
        int (*real)(void *) = (int (*)(void *))dlsym(RTLD_NEXT, "AudioStreamPrepare");
        return real ? real(stream) : kUnsupportedErr;
    }
    main_audio = stock_main(stream, &audio_type);
    if (main_audio) {
        struct timespec until;
        pthread_mutex_lock(&route_lock);
        added = spa_media_route_stock_begin_type(&route, stream, audio_type);
        pthread_mutex_unlock(&route_lock);
        if (added == 1) LOG_WARN(LOG_MODULE, "stock main stream prepare audioType=%d", (int)audio_type);
        /* Give the player up to 400 ms to let go of the device. */
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += 400000000L;
        if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
        pthread_mutex_lock(&lock);
        pthread_cond_broadcast(&cond);
        while (g.sink_open && !pthread_cond_timedwait(&cond, &lock, &until)) {}
        pthread_mutex_unlock(&lock);
    }
    result = st.prepare(stream);
    if (main_audio && added == 1 && result) {
        pthread_mutex_lock(&route_lock);
        (void)spa_media_route_stock_end(&route, stream, now_ns());
        pthread_mutex_unlock(&route_lock);
    }
    return result;
}

HOOK_EXPORT void AudioStreamStop(void *stream, unsigned char drain)
{
    int32_t audio_type = 0;
    int main_audio;
    if (!st_ok()) {
        void (*real)(void *, unsigned char) =
            (void (*)(void *, unsigned char))dlsym(RTLD_NEXT, "AudioStreamStop");
        if (real) real(stream, drain);
        return;
    }
    main_audio = stock_main(stream, &audio_type);
    if (main_audio) {
        pthread_mutex_lock(&route_lock);
        (void)spa_media_route_stock_begin_type(&route, stream, audio_type);
        pthread_mutex_unlock(&route_lock);
    }
    st.stop(stream, drain);
    if (main_audio) {
        pthread_mutex_lock(&route_lock);
        (void)spa_media_route_stock_end(&route, stream, now_ns());
        pthread_mutex_unlock(&route_lock);
    }
}

/* ---- receiver thread ---------------------------------------------------- */
static void *rx_main(void *arg)
{
    uint32_t generation = (uint32_t)(uintptr_t)arg;
    uint8_t *frame = malloc(FRAME_MAX), *plain = malloc(FRAME_MAX), chunk[4096], key[SPA_APAP_KEY_SIZE];
    spa_apap_framer_t framer;
    struct pollfd p;
    int fd = -1, listen_fd;
    if (!frame || !plain) goto out;
    spa_apap_framer_init(&framer, frame, FRAME_MAX);
    pthread_mutex_lock(&lock);
    listen_fd = g.listen_fd;
    memcpy(key, g.key, sizeof(key));
    pthread_mutex_unlock(&lock);
    for (;;) {
        int stop, full;
        pthread_mutex_lock(&lock);
        stop = g.stop || g.generation != generation;
        full = g.life_on && spa_apap_lifecycle_saturated(&g.life);
        pthread_mutex_unlock(&lock);
        if (stop) break;
        if (fd < 0) {
            p.fd = listen_fd; p.events = POLLIN; p.revents = 0;
            if (poll(&p, 1, 200) <= 0) continue;
            fd = accept(listen_fd, NULL, NULL);
            if (fd < 0) continue;
            pthread_mutex_lock(&lock);
            if (g.generation == generation && !g.stop) g.client_fd = fd;
            pthread_mutex_unlock(&lock);
            LOG_WARN(LOG_MODULE, "buffered stream connected");
            continue;
        }
        if (full) { nap_ms(20); continue; }      /* TCP back-pressure: do not read ahead */
        p.fd = fd; p.events = POLLIN; p.revents = 0;
        if (poll(&p, 1, 200) <= 0) continue;
        {
            ssize_t n = recv(fd, chunk, spa_apap_framer_want(&framer, sizeof(chunk)), 0);
            size_t off = 0;
            if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                LOG_WARN(LOG_MODULE, "buffered stream closed by the phone (%s)", n ? "error" : "end");
                break;
            }
            if (n < 0) continue;
            while (off < (size_t)n) {
                const uint8_t *packet; size_t length, used = 0, plain_len = 0;
                int variant = 0, r = spa_apap_framer_push(&framer, chunk + off, (size_t)n - off, &used, &packet, &length);
                off += used;
                if (r < 0) { LOG_WARN(LOG_MODULE, "buffered stream framing error; receiver stops"); goto out; }
                if (r == 0) break;
                if (length < SPA_APAP_HEADER_SIZE + SPA_APAP_OVERHEAD ||
                    !spa_apap_open(key, packet, length, plain, FRAME_MAX, &plain_len, &variant)) {
                    pthread_mutex_lock(&lock); g.bad_auth++; pthread_mutex_unlock(&lock);
                    continue;
                }
                for (;;) {
                    int res, crossed = 0;
                    pthread_mutex_lock(&lock);
                    if (g.stop || g.generation != generation) { pthread_mutex_unlock(&lock); goto out; }
                    res = spa_apap_lifecycle_enqueue(&g.life, plain, plain_len, cp103_packet_sequence(packet),
                                                     cp103_packet_rtp(packet), &crossed);
                    if (res == SPA_APAP_ENQUEUE_QUEUED) { g.packets++; pthread_cond_broadcast(&cond); }
                    else if (res == SPA_APAP_ENQUEUE_NO_MEMORY) g.dropped++;
                    pthread_mutex_unlock(&lock);
                    if (res != SPA_APAP_ENQUEUE_FULL) break;
                    nap_ms(20);
                }
            }
        }
    }
out:
    if (fd >= 0) {
        pthread_mutex_lock(&lock);
        if (g.client_fd == fd) g.client_fd = -1;
        pthread_mutex_unlock(&lock);
        close(fd);
    }
    memset(key, 0, sizeof(key));
    free(frame); free(plain);
    return NULL;
}

/* ---- player thread ------------------------------------------------------ */
struct player {
    struct sink sink;
    cp_nvaac *aac;
    spa_apac_decoder_t *apac; uint8_t *cookie; size_t cookie_len; uint32_t layout, channels;
    float decoded[CP103_FRAMES * SPA_APAC_MAX_CHANNELS], work[CP103_FRAMES * 6];
    int16_t pcm[CP103_FRAMES * 6];
    cp103_limiter lim;
    cp103_chstats stats;
};

static void player_reset_decoders(struct player *p)
{
    const spa_apac_codec_api_t *api = apac_api();
    if (p->aac) cp_nvaac_reset(p->aac);
    if (p->apac && api) api->reset(p->apac);
}

static void player_free(struct player *p)
{
    const spa_apac_codec_api_t *api = apac_api();
    if (p->lim.blocks)
        LOG_WARN(LOG_MODULE, "limiter blocks=%llu limited=%llu min_gain=%d%%",
                 (unsigned long long)p->lim.blocks, (unsigned long long)p->lim.limited,
                 (int)(p->lim.min_gain * 100.0f + 0.5f));
    sink_close(&p->sink);
    if (p->aac) cp_nvaac_destroy(p->aac);
    if (p->apac && api) api->destroy(p->apac);
    free(p->cookie);
    free(p);
}

static void sink_state(int open)
{
    pthread_mutex_lock(&lock);
    g.sink_open = open;
    pthread_cond_broadcast(&cond);
    pthread_mutex_unlock(&lock);
}

/* One line per stream after ~30 s of multichannel audio, in the decoder's
 * own channel order: level (dBFS), share of energy below ~120 Hz, and the
 * correlation (x100) of the pairs that tell fronts, surrounds and heights
 * apart. The LFE is the channel with a low share near 100. */
static void player_log_stats(const struct player *p)
{
    const cp103_chstats *s = &p->stats;
    char line[256];
    size_t n = 0;
    unsigned c, a, b;
    static const unsigned char pairs[][2] = { {0,1},{1,2},{0,2},{3,4},{4,5},{6,7},{0,4},{1,5},{0,6},{1,7},{4,6},{5,7} };
    line[0] = 0;
    for (c = 0; c < s->channels && n < sizeof(line); ++c)
        n += (size_t)snprintf(line + n, sizeof(line) - n, " ch%u=%ddB/%d%%", c,
                              cp103_chstats_db10(s, c) / 10, cp103_chstats_low_pct(s, c));
    LOG_WARN(LOG_MODULE, "channel stats layout=%#x level/low:%s", (unsigned)p->layout, line);
    n = 0; line[0] = 0;
    for (a = 0; a < sizeof(pairs) / sizeof(pairs[0]) && n < sizeof(line); ++a) {
        c = pairs[a][0]; b = pairs[a][1];
        if (b >= s->channels) continue;
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %u%u=%d", c, b, cp103_chstats_corr(s, c, b));
    }
    LOG_WARN(LOG_MODULE, "channel stats layout=%#x corr:%s", (unsigned)p->layout, line);
}

/* Decode one stored packet (extension fields + access unit). Returns frames
 * in p->pcm and sets *channels (6 or 2); 0 frames when nothing is playable. */
static unsigned player_decode(struct player *p, const uint8_t *plain, size_t length, int64_t setup_index,
                              unsigned want_six, unsigned *channels, size_t *first)
{
    spa_apap_extension_t ext;
    const uint8_t *au; size_t au_len, start = 0, count = 0;
    int64_t index;
    unsigned frames = 0;
    *channels = 0; *first = 0;
    memset(&ext, 0, sizeof(ext));
    if (!spa_apap_parse_extension(plain, length, &ext, &au, &au_len) || !au_len) return 0;
    index = ext.hasFormatIndex ? (int64_t)ext.formatIndex : setup_index;
    if (index == CP103_AAC_LC_48K) {
        if (!p->aac) p->aac = cp_nvaac_create(CP103_RATE, 2);
        if (!p->aac || cp_nvaac_decode(p->aac, au, au_len, p->pcm, CP103_FRAMES * 2, &frames)) return 0;
        *channels = 2;
    } else {
        const spa_apac_codec_api_t *api = apac_api();
        uint32_t got = 0;
        if (!api) return 0;
        if (ext.magicCookie && ext.magicCookieLength && ext.magicCookieLength <= CP103_COOKIE_BYTES_MAX &&
            (!p->apac || p->cookie_len != ext.magicCookieLength ||
             memcmp(p->cookie, ext.magicCookie, p->cookie_len))) {
            /* The cookie inside the packet decides the decoder. */
            spa_apac_stream_info_t si;
            uint32_t ch = 0, fl = 0, sr = 0;
            uint8_t *copy = malloc(ext.magicCookieLength);
            if (!copy) return 0;
            memcpy(copy, ext.magicCookie, ext.magicCookieLength);
            if (p->apac) { api->destroy(p->apac); p->apac = NULL; }
            free(p->cookie); p->cookie = copy; p->cookie_len = ext.magicCookieLength;
            memset(&si, 0, sizeof(si));
            if (api->create(copy, p->cookie_len, &p->apac, &ch, &fl, &sr) != SPA_APAC_OK || !p->apac ||
                fl != CP103_FRAMES || sr != CP103_RATE || ch > SPA_APAC_MAX_CHANNELS ||
                api->getInfo(p->apac, &si) != SPA_APAC_OK) {
                if (p->apac) { api->destroy(p->apac); p->apac = NULL; }
                LOG_WARN(LOG_MODULE, "APAC stream refused channels=%u frames=%u rate=%u", ch, fl, sr);
                return 0;
            }
            p->channels = ch; p->layout = si.channelLayoutTag;
            LOG_WARN(LOG_MODULE, "APAC decoder ready index=%lld channels=%u layout=%#x",
                     (long long)index, ch, (unsigned)p->layout);
            cp103_chstats_reset(&p->stats, ch > 2 ? ch : 0);
        }
        if (!p->apac) return 0;
        if (api->decodeF32(p->apac, au, au_len, p->decoded, CP103_FRAMES * SPA_APAC_MAX_CHANNELS, &got) != SPA_APAC_OK ||
            got > CP103_FRAMES) { api->reset(p->apac); return 0; }
        frames = got;
        if (cp103_chstats_add(&p->stats, p->decoded, frames)) player_log_stats(p);
        *channels = cp103_render_apac(p->decoded, p->channels, p->layout, frames, want_six ? 6 : 2,
                                      p->work, p->pcm, &p->lim);
        if (!*channels) return 0;
    }
    spa_apap_trim_window(&ext, CP103_RATE, frames, &start, &count);
    *first = start;
    return (unsigned)count;
}

static void *play_main(void *arg)
{
    uint32_t generation = (uint32_t)(uintptr_t)arg;
    struct player *p = calloc(1, sizeof(*p));
    unsigned seen_flushes = 0, primed = 0, need = CP103_PRIME_PACKETS;
    uint64_t idle_since = 0, retry_after = 0;
    if (!p) return NULL;
    cp103_limiter_init(&p->lim);
    for (;;) {
        const uint8_t *plain; size_t length = 0, first = 0;
        uint32_t seq = 0, rtp = 0;
        unsigned frames, channels = 0, six;
        int stop, playing, discard, blocked;
        int64_t index;
        pthread_mutex_lock(&lock);
        stop = g.stop || g.generation != generation;
        playing = spa_apap_lifecycle_playing(&g.life);
        if (!stop && g.flushes != seen_flushes) {
            seen_flushes = g.flushes; primed = 0; need = CP103_REPRIME_PACKETS;
            p->sink.staged = 0;
            pthread_mutex_unlock(&lock);
            player_reset_decoders(p);
            continue;
        }
        if (!stop && playing && !primed &&
            (g.life.queued_packets >= need || spa_apap_lifecycle_saturated(&g.life))) primed = 1;
        six = !g.six_refused;
        index = g.index;
        pthread_mutex_unlock(&lock);
        if (stop) break;
        blocked = route_blocked();
        if (!playing || !primed || blocked || now_ns() < retry_after) {
            /* Paused, filling, or a stock stream owns the route: let go of the device. */
            if (p->sink.handle && (blocked || !playing || (idle_since && now_ns() - idle_since > UINT64_C(3000000000)))) {
                sink_close(&p->sink);
                sink_state(0);
                if (!blocked) route_release();
            }
            if (!idle_since) idle_since = now_ns();
            pthread_mutex_lock(&lock);
            if (!g.stop && g.generation == generation) {
                struct timespec until;
                clock_gettime(CLOCK_REALTIME, &until);
                until.tv_nsec += 20000000L;
                if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
                (void)pthread_cond_timedwait(&cond, &lock, &until);
            }
            pthread_mutex_unlock(&lock);
            continue;
        }
        pthread_mutex_lock(&lock);
        plain = spa_apap_lifecycle_take(&g.life, &length, &seq, &rtp);
        if (!plain && primed) { primed = 0; need = CP103_REPRIME_PACKETS; g.underruns++; }
        pthread_mutex_unlock(&lock);
        if (!plain) continue;
        idle_since = 0;
        frames = player_decode(p, plain, length, index, six, &channels, &first);
        pthread_mutex_lock(&lock);
        discard = g.life.inflight_discard || g.flushes != seen_flushes;
        spa_apap_lifecycle_finish(&g.life, 0);
        if (!frames && !discard) g.bad_decode++;
        pthread_mutex_unlock(&lock);
        if (!frames || discard) continue;
        if (p->sink.handle && p->sink.channels != channels) { sink_close(&p->sink); sink_state(0); }
        if (!p->sink.handle) {
            int err;
            if (!route_claim()) continue;
            sink_state(1);
            err = sink_open(&p->sink, channels);
            if (err && channels == 6) {
                /* The device refused six channels: stereo for the rest of the session. */
                LOG_WARN(LOG_MODULE, "device refused 6 channels status=%d; stereo fold-down", err);
                note("device refused 6 channels status=%d; stereo fold-down", err);
                pthread_mutex_lock(&lock); g.six_refused = 1; pthread_mutex_unlock(&lock);
                sink_state(0);
                continue;
            }
            if (err) {
                LOG_WARN(LOG_MODULE, "device open failed status=%d", err);
                sink_state(0); route_release();
                retry_after = now_ns() + UINT64_C(1000000000);
                continue;
            }
            LOG_WARN(LOG_MODULE, "device open channels=%u mask=%#x period=%u", channels,
                     channels == 6 ? CP103_MASK_5_1 : CP103_MASK_STEREO, p->sink.period);
        }
        /* Stage, then hand whole device periods over. */
        if (p->sink.staged + frames > STAGE_FRAMES) p->sink.staged = 0;
        memcpy(p->sink.stage + (size_t)p->sink.staged * channels, p->pcm + first * channels,
               (size_t)frames * channels * sizeof(int16_t));
        p->sink.staged += frames;
        while (p->sink.staged >= p->sink.period) {
            uint64_t now = now_ns(), played = (now - p->sink.since_ns) / 1000u * CP103_RATE / 1000000u;
            int r, again;
            pthread_mutex_lock(&lock);
            again = !g.stop && g.generation == generation && g.flushes == seen_flushes &&
                    spa_apap_lifecycle_playing(&g.life);
            pthread_mutex_unlock(&lock);
            if (!again || route_blocked()) break;
            if (played > p->sink.written) { p->sink.since_ns = now; p->sink.written = 0; played = 0; }
            if (p->sink.written - played > LEAD_MAX) { nap_ms(10); continue; }
            r = nv.write(p->sink.handle, p->sink.stage, p->sink.period * channels * 2u, p->sink.header, 1);
            if (r == 4) continue;                  /* device full: it already waited one period */
            if (r) {
                LOG_WARN(LOG_MODULE, "device write failed status=%d", r);
                pthread_mutex_lock(&lock); g.write_errors++; pthread_mutex_unlock(&lock);
                sink_close(&p->sink); sink_state(0); route_release();
                retry_after = now_ns() + UINT64_C(1000000000);
                break;
            }
            p->sink.written += p->sink.period;
            p->sink.staged -= p->sink.period;
            memmove(p->sink.stage, p->sink.stage + (size_t)p->sink.period * channels,
                    (size_t)p->sink.staged * channels * sizeof(int16_t));
            pthread_mutex_lock(&lock);
            g.commit.have = 1;
            g.commit.rtp = rtp + (uint32_t)first + frames - p->sink.staged;
            g.commit.pending = p->sink.written > played ? p->sink.written - played : 0;
            g.commit.at_ns = now;
            pthread_mutex_unlock(&lock);
        }
    }
    if (p->sink.handle) { sink_close(&p->sink); sink_state(0); route_release(); }
    player_free(p);
    return NULL;
}

/* ---- start / stop ------------------------------------------------------- */
static void receiver_stop(void *session)
{
    pthread_t rx, play;
    int rx_on, play_on, lfd, cfd;
    pthread_mutex_lock(&lock);
    if (!g.running || (session && g.session != session)) { pthread_mutex_unlock(&lock); return; }
    g.stop = 1;
    rx = g.rx; play = g.play; rx_on = g.rx_on; play_on = g.play_on;
    lfd = g.listen_fd; cfd = g.client_fd;
    g.rx_on = g.play_on = 0;
    if (cfd >= 0) shutdown(cfd, SHUT_RDWR);
    pthread_cond_broadcast(&cond);
    pthread_mutex_unlock(&lock);
    if (rx_on) pthread_join(rx, NULL);
    if (play_on) pthread_join(play, NULL);
    if (lfd >= 0) close(lfd);
    pthread_mutex_lock(&lock);
    LOG_WARN(LOG_MODULE, "buffered stream stopped packets=%llu auth_fail=%llu decode_fail=%llu dropped=%llu "
             "write_errors=%llu underruns=%llu flushes=%u",
             (unsigned long long)g.packets, (unsigned long long)g.bad_auth, (unsigned long long)g.bad_decode,
             (unsigned long long)g.dropped, (unsigned long long)g.write_errors,
             (unsigned long long)g.underruns, g.flushes);
    if (g.life_on) { spa_apap_lifecycle_dispose(&g.life); g.life_on = 0; }
    memset(g.key, 0, sizeof(g.key));
    g.listen_fd = g.client_fd = -1;
    g.running = 0; g.session = NULL;
    pthread_mutex_unlock(&lock);
}

static int receiver_start(void *session, void *response)
{
    uint8_t family;
    int port = 0, sock = -1, err, size;
    int64_t dynamic;
    uint32_t generation;
    void *desc;
    cp103_offer o = session_offer(session);
    receiver_stop(NULL);
    memcpy(&family, (const uint8_t *)session + CP103_SESSION_FAMILY, 1);
    err = st.socket_open(family, SOCK_STREAM, 6, -DATA_PORT, &port, -180224, &sock);
    if (!err && (sock < 0 || port != DATA_PORT)) err = kUnsupportedErr;   /* only this port is open in the firewall */
    if (err) {
        LOG_WARN(LOG_MODULE, "buffered data port unavailable status=%d port=%d", err, port);
        if (sock >= 0) close(sock);
        return err;
    }
    size = cp103_buffer_size(&o);
    pthread_mutex_lock(&lock);
    if (!g.pending.valid || g.pending.session != session) { pthread_mutex_unlock(&lock); close(sock); return kStateErr; }
    if (!++g.generation) ++g.generation;
    generation = g.generation;
    g.session = session; g.stop = 0; g.running = 1;
    memcpy(g.key, g.pending.key, sizeof(g.key));
    memset(g.pending.key, 0, sizeof(g.pending.key));
    g.pending.valid = 0;
    g.index = g.pending.index; dynamic = g.pending.dynamic_id;
    g.listen_fd = sock; g.client_fd = -1;
    spa_apap_lifecycle_init(&g.life, (size_t)size); g.life_on = 1;
    g.rate = 0; g.flushes = 0; g.six_refused = 0;
    memset(&g.anchor, 0, sizeof(g.anchor)); memset(&g.net, 0, sizeof(g.net)); memset(&g.commit, 0, sizeof(g.commit));
    g.packets = g.bad_auth = g.bad_decode = g.dropped = g.write_errors = g.underruns = 0;
    g.rx_on = !pthread_create(&g.rx, NULL, rx_main, (void *)(uintptr_t)generation);
    g.play_on = g.rx_on && !pthread_create(&g.play, NULL, play_main, (void *)(uintptr_t)generation);
    err = g.rx_on && g.play_on ? 0 : kNoMemoryErr;
    pthread_mutex_unlock(&lock);
    desc = err ? NULL : st.dict(NULL, 0, st.keys, st.values);
    if (!err && !desc) err = kNoMemoryErr;
    if (!err) {
        void *streams = streams_of(response);
        if (d_set(desc, "type", CP103_STREAM_TYPE) || d_set(desc, "dataPort", port) ||
            d_set(desc, "audioBufferSize", size) ||
            d_set(desc, "arrivalToRenderLatencyMs", CP103_OUTPUT_LATENCY_MS) ||
            (dynamic && d_set(desc, "streamID", (int64_t)(((uint64_t)generation << 32) | 1u)))) err = kNoMemoryErr;
        else if (streams) st.append(streams, desc);
        else {
            streams = st.array(NULL, 0, st.arr_cb);
            if (!streams) err = kNoMemoryErr;
            else { st.append(streams, desc); err = d_put(response, "streams", streams) ? kNoMemoryErr : 0; st.release(streams); }
        }
    }
    if (desc) st.release(desc);
    if (err) { receiver_stop(session); return err; }
    LOG_WARN(LOG_MODULE, "buffered stream ready index=%lld port=%d buffer=%d", (long long)g.index, port, size);
    note("buffered stream ready index=%lld", (long long)g.index);
    return 0;
}

void cp_spatial103_setup_response(hook_setup_ctx_t *setup)
{
    void *proposed;
    int pending;
    if (!setup || setup->result || !setup->session || !setup->request || !setup->response || !st_ok()) return;
    proposed = d_get(setup->request, "features");
    if (proposed) {
        /* Control SETUP: accept the feature only when the phone proposed it
         * and this session was offered the stream. */
        cp103_offer o = session_offer(setup->session);
        void *current = d_get(setup->response, "enabledFeatures"), *merged, *token;
        long i, n;
        if (!o.count || !array_has(proposed, "mainBuffered")) return;
        if (!array_has(current, "mainBuffered")) {
            merged = st.array(NULL, 0, st.arr_cb);
            token = K("mainBuffered");
            if (!merged || !token) { if (merged) st.release(merged); if (token) st.release(token); return; }
            n = current && st.type(current) == st.array_type() ? st.count(current) : 0;
            for (i = 0; i < n; ++i) { void *e = st.at(current, i); if (e) st.append(merged, e); }
            st.append(merged, token);
            i = d_put(setup->response, "enabledFeatures", merged);
            st.release(token); st.release(merged);
            if (i) return;
        }
        pthread_mutex_lock(&lock);
        g.contract_session = setup->session;
        pthread_mutex_unlock(&lock);
        LOG_WARN(LOG_MODULE, "buffered media negotiated for this session (Dolby label %s)",
                 cp103_offer_has_apac(&o) && cf_true() ? "on" : "off");
        return;
    }
    if (!find_stream(setup->request, CP103_STREAM_TYPE)) return;
    pthread_mutex_lock(&lock);
    pending = g.pending.valid && g.pending.session == setup->session;
    pthread_mutex_unlock(&lock);
    if (!pending) return;
    setup->result = receiver_start(setup->session, setup->response);
}

void cp_spatial103_teardown(void *session, void *request)
{
    if (!st.ready) return;
    if (!request || find_stream(request, CP103_STREAM_TYPE)) receiver_stop(session);
    if (!request) {
        pthread_mutex_lock(&lock);
        if (g.contract_session == session) g.contract_session = NULL;
        if (g.offer_session == session) g.offer_valid = 0;
        if (g.pending.session == session) { g.pending.valid = 0; memset(g.pending.key, 0, sizeof(g.pending.key)); }
        pthread_mutex_unlock(&lock);
    }
}

/* ---- playback control --------------------------------------------------- */
static int read_time(const void *d, const char *rtp, const char *value, const char *scale, cp103_time *out)
{
    cp103_time t;
    memset(&t, 0, sizeof(t));
    if (!d_int(d, value, &t.value) || !d_int(d, scale, &t.scale) || !t.scale) return 0;
    if (!d_int(d, rtp, &t.rtp)) t.rtp = (int64_t)cp103_media_to_rtp(t.value, t.scale);
    t.valid = 1;
    *out = t;
    return 1;
}

static void net_now(void *session, uint32_t lead_ms, cp103_net_time *out)
{
    void *clock = NULL;
    memcpy(&clock, (const uint8_t *)session + CP103_SESSION_CLOCK, sizeof(clock));
    if (clock) {
        air_time t;
        memset(&t, 0, sizeof(t));
        st.clock_near(clock, &t, st.up_ticks() + (lead_ms ? st.ms_to_ticks(lead_ms) : 0));
        memset(out, 0, sizeof(*out));
        out->valid = 1; out->secs = (int64_t)(int32_t)t.secs; out->frac = (int64_t)t.frac;
    } else {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        cp103_wall_net_time((int64_t)ts.tv_sec, ts.tv_nsec, lead_ms, out);
    }
}

static int reply(void *http, int status, void *dict)
{
    int err;
    if (dict) {
        void *data = st.serialize(NULL, dict, 200, 0, NULL);
        if (!data) return st.http_init(http, 500) ? kNoMemoryErr : st.http_send(http);
        err = st.http_simple(http, status, "application/x-apple-binary-plist", st.bytes(data), (size_t)st.length(data));
        st.release(data);
        return err;
    }
    err = st.http_init(http, status);
    return err ? err : st.http_send(http);
}

static int set_anchor_reply(void *dict, const cp103_time *t, const cp103_net_time *n)
{
    return d_set(dict, "rtpTime", t->rtp) || d_set(dict, "mediaTimeValue", t->value) ||
           d_set(dict, "mediaTimeScale", t->scale) || d_set(dict, "networkTimeSecs", n->secs) ||
           d_set(dict, "networkTimeFrac", n->frac) || d_set(dict, "networkTimeTimelineID", n->timeline) ||
           d_set(dict, "networkTimeFlags", n->flags) || d_set(dict, "status", 0);
}

int cp_spatial103_request(void *http, void *message, void *session, int *result)
{
    int verb, ours, current, status = 200, live = 0;
    void *params = NULL, *answer = NULL;
    int64_t rate = 0;
    cp103_time anchor, base;
    cp103_net_time net;
    cp103_commit commit;
    if (!http || !message || !session || !result || !st.ready) return 0;
    verb = cp103_verb(cp210_ptr(message, CP210_MSG_METHOD_PTR), cp210_get(message, CP210_MSG_METHOD_LENGTH),
                      cp210_ptr(message, CP210_MSG_PATH_PTR), cp210_get(message, CP210_MSG_PATH_LENGTH));
    if (!verb) return 0;
    pthread_mutex_lock(&lock);
    ours = g.contract_session == session || (g.running && g.session == session);
    current = g.running && !g.stop && g.session == session;
    pthread_mutex_unlock(&lock);
    if (!ours) return 0;                 /* feature not negotiated: stock answers as before */
    memset(&anchor, 0, sizeof(anchor)); memset(&net, 0, sizeof(net));
    if (verb == CP103_VERB_COOKIE) goto done;   /* every packet carries its own cookie */
    if (cp210_get(message, CP210_MSG_BODY_OFFSET)) {
        int err = 0;
        params = st.parse(cp210_ptr(message, CP210_MSG_BODY_PTR), cp210_get(message, CP210_MSG_BODY_OFFSET),
                          1, st.dict_type(), &err);
    }
    if (!params) { status = 400; goto done; }
    if (verb != CP103_VERB_FLUSH && !d_int(params, "rate", &rate)) { status = 400; goto done; }
    if (!current) goto done;             /* late request for a stream that is gone: plain 200 */
    switch (verb) {
    case CP103_VERB_SET_RATE_ANCHOR: {
        cp103_time given; cp103_net_time given_net;
        int have = rate == 1 && read_time(params, "rtpTime", "mediaTimeValue", "mediaTimeScale", &given);
        memset(&given_net, 0, sizeof(given_net));
        if (have && d_int(params, "networkTimeSecs", &given_net.secs) && d_int(params, "networkTimeFrac", &given_net.frac)) {
            (void)d_int(params, "networkTimeTimelineID", &given_net.timeline);
            (void)d_int(params, "networkTimeFlags", &given_net.flags);
            given_net.valid = 1;
        }
        pthread_mutex_lock(&lock);
        g.rate = rate;
        if (have) { g.anchor = given; if (given_net.valid) g.net = given_net; }
        spa_apap_lifecycle_set_rate(&g.life, rate);
        base = g.anchor; commit = g.commit;
        pthread_cond_broadcast(&cond);
        pthread_mutex_unlock(&lock);
        if (rate == 0 && cp103_live_anchor(&base, &commit, 0, now_ns(), 1, &anchor) && anchor.valid) {
            /* A pause is answered with the first position not yet played. */
            answer = st.dict(NULL, 0, st.keys, st.values);
            if (answer && (d_set(answer, "rtpTime", anchor.rtp) || d_set(answer, "mediaTimeValue", anchor.value) ||
                           d_set(answer, "mediaTimeScale", anchor.scale))) { st.release(answer); answer = NULL; }
        }
        LOG_WARN(LOG_MODULE, "rate+anchor rate=%lld anchor=%d", (long long)rate, have);
        break;
    }
    case CP103_VERB_SET_RATE:
    case CP103_VERB_GET_ANCHOR: {
        cp103_time given;
        int have = verb == CP103_VERB_SET_RATE && rate == 1 &&
                   read_time(params, "rtpTime", "mediaTimeValue", "mediaTimeScale", &given);
        pthread_mutex_lock(&lock);
        if (verb == CP103_VERB_SET_RATE) {
            g.rate = rate;
            if (have) g.anchor = given;
            spa_apap_lifecycle_set_rate(&g.life, rate);
            pthread_cond_broadcast(&cond);
        }
        base = g.anchor; commit = g.commit; current = g.rate == 1;
        pthread_mutex_unlock(&lock);
        if (have) anchor = given;
        else live = cp103_live_anchor(&base, &commit, current, now_ns(), 0, &anchor);
        if (!anchor.valid) { anchor.valid = 1; anchor.scale = CP103_RATE; }
        /* Not yet sounding: the position is due one lead time from now. */
        net_now(session, live ? 0 : CP103_ANCHOR_LEAD_MS + (have ? CP103_OUTPUT_LATENCY_MS : 0), &net);
        pthread_mutex_lock(&lock); g.net = net; pthread_mutex_unlock(&lock);
        answer = st.dict(NULL, 0, st.keys, st.values);
        if (!answer || set_anchor_reply(answer, &anchor, &net)) { status = 500; if (answer) st.release(answer); answer = NULL; }
        if (verb == CP103_VERB_SET_RATE) LOG_WARN(LOG_MODULE, "rate=%lld live=%d", (long long)rate, live);
        break;
    }
    case CP103_VERB_FLUSH: {
        spa_apap_flush_range_t range;
        cp103_time from, until;
        int64_t v = 0;
        size_t packets = 0, bytes = 0;
        memset(&range, 0, sizeof(range));
        if (d_int(params, "flushFromSeq", &v)) { range.have_from_sequence = 1; range.from_sequence = (uint32_t)v; }
        if (d_int(params, "flushUntilSeq", &v)) { range.have_until_sequence = 1; range.until_sequence = (uint32_t)v; }
        if (read_time(params, "flushFromTS", "flushFromMediaTimeValue", "flushFromMediaTimeScale", &from)) {
            range.have_from_rtp = 1; range.from_rtp = (uint32_t)from.rtp;
        }
        memset(&until, 0, sizeof(until));
        if (read_time(params, "flushUntilTS", "flushUntilMediaTimeValue", "flushUntilMediaTimeScale", &until)) {
            range.have_until_rtp = 1; range.until_rtp = (uint32_t)until.rtp;
        }
        if (!range.have_from_sequence && !range.have_from_rtp && !range.have_until_sequence && !range.have_until_rtp) {
            /* Boundaries present but empty are a flush of nothing. */
            if (!d_int(params, "flushFromMediaTimeScale", &v) && !d_int(params, "flushUntilMediaTimeScale", &v)) status = 400;
            break;
        }
        pthread_mutex_lock(&lock);
        if (until.valid) g.anchor = until;
        spa_apap_lifecycle_begin_flush(&g.life, &range, &packets, &bytes);
        g.flushes++;
        pthread_cond_broadcast(&cond);
        pthread_mutex_unlock(&lock);
        answer = st.dict(NULL, 0, st.keys, st.values);
        LOG_WARN(LOG_MODULE, "flush removed packets=%u", (unsigned)packets);
        break;
    }
    default: break;
    }
done:
    *result = reply(http, status, answer);
    if (answer) st.release(answer);
    if (params) st.release(params);
    return 1;
}
