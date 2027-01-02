#include "stubs.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { T_STR = 1, T_NUM, T_DATA, T_ARR, T_DICT };
struct obj { int type; char *s; int64_t n; uint8_t *bytes; long len; struct obj **items, **keys; long count; };
struct stub_state stub = { .nv_max_channels = 6 };
const char kCFLDictionaryKeyCallBacksCFLTypes = 1, kCFLDictionaryValueCallBacksCFLTypes = 1, kCFLArrayCallBacksCFLTypes = 1;
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
/* libairplay exports kCFLBooleanTrue as a pointer to the singleton. */
static struct obj true_obj = { .type = T_NUM, .n = 1 };
const void *kCFLBooleanTrue = &true_obj;

static obj *make(int type) { obj *o = calloc(1, sizeof(*o)); o->type = type; return o; }
void *CFStringCreateWithCString(void *a, const char *s, unsigned e) { obj *o = make(T_STR); (void)a; (void)e; o->s = strdup(s); return o; }
void CFRelease(const void *o) { (void)o; }                 /* the test leaks on purpose */
void *CFNumberCreateInt64(int64_t n) { obj *o = make(T_NUM); o->n = n; return o; }
int64_t stub_number(const void *n) { return ((const obj *)n)->n; }
void *stub_data(const void *bytes, long length) { obj *o = make(T_DATA); o->bytes = malloc((size_t)length); memcpy(o->bytes, bytes, (size_t)length); o->len = length; return o; }
uint32_t CFGetTypeID(const void *o) { return (uint32_t)((const obj *)o)->type; }
uint32_t CFDictionaryGetTypeID(void) { return T_DICT; }
uint32_t CFArrayGetTypeID(void) { return T_ARR; }
uint32_t CFDataGetTypeID(void) { return T_DATA; }
unsigned char CFEqual(const void *a, const void *b)
{
    const obj *x = a, *y = b;
    if (x->type != y->type) return 0;
    if (x->type == T_STR) return !strcmp(x->s, y->s);
    if (x->type == T_NUM) return x->n == y->n;
    return x == y;
}
void *CFDictionaryCreateMutable(void *a, long c, const void *k, const void *v) { (void)a; (void)c; (void)k; (void)v; return make(T_DICT); }
void *CFArrayCreateMutable(void *a, long c, const void *cb) { (void)a; (void)c; (void)cb; return make(T_ARR); }
void CFArrayAppendValue(void *array, const void *value)
{
    obj *a = array;
    a->items = realloc(a->items, sizeof(obj *) * (size_t)(a->count + 1));
    a->items[a->count++] = (obj *)value;
    stub.mutations++;
}
long CFArrayGetCount(const void *a) { return ((const obj *)a)->count; }
void *CFArrayGetValueAtIndex(const void *a, long i) { return ((const obj *)a)->items[i]; }
void *CFDictionaryGetValue(const void *dict, const void *key)
{
    const obj *d = dict; long i;
    for (i = 0; i < d->count; ++i) if (CFEqual(d->keys[i], key)) return d->items[i];
    return NULL;
}
void CFDictionarySetValue(void *dict, const void *key, const void *value)
{
    obj *d = dict; long i;
    stub.mutations++;
    for (i = 0; i < d->count; ++i) if (CFEqual(d->keys[i], key)) { d->items[i] = (obj *)value; return; }
    d->keys = realloc(d->keys, sizeof(obj *) * (size_t)(d->count + 1));
    d->items = realloc(d->items, sizeof(obj *) * (size_t)(d->count + 1));
    d->keys[d->count] = CFStringCreateWithCString(NULL, ((const obj *)key)->s, 0);
    d->items[d->count++] = (obj *)value;
}
void CFDictionarySetInt64(void *dict, const void *key, int64_t n) { CFDictionarySetValue(dict, key, CFNumberCreateInt64(n)); }
int64_t CFDictionaryGetInt64(const void *dict, const void *key, int *err)
{
    obj *v = CFDictionaryGetValue(dict, key);
    if (!v || v->type != T_NUM) { if (err) *err = -6727; return 0; }
    if (err) *err = 0;
    return v->n;
}
int CFStringGetCString(const void *s, char *out, long cap, unsigned e)
{
    const obj *o = s; (void)e;
    if (o->type != T_STR || (long)strlen(o->s) >= cap) return 0;
    strcpy(out, o->s);
    return 1;
}
const uint8_t *CFDataGetBytePtr(const void *d) { return ((const obj *)d)->bytes; }
long CFDataGetLength(const void *d) { return ((const obj *)d)->len; }
/* "Plist bytes" in this test are the address of an object. */
void *CFCreateWithPlistBytes(const void *bytes, size_t n, uint32_t flags, uint32_t type, int *err)
{
    obj *o; (void)flags;
    if (n != sizeof(o)) { if (err) *err = -6705; return NULL; }
    memcpy(&o, bytes, sizeof(o));
    if (!o || (uint32_t)o->type != type) { if (err) *err = -6705; return NULL; }
    return o;
}
void *CFPropertyListCreateData(void *a, const void *plist, long format, long options, void **err)
{ (void)a; (void)format; (void)options; (void)err; return stub_data(&plist, sizeof(plist)); }

int HTTPConnectionInitResponse(void *http, int status) { (void)http; stub.reply_status = status; stub.reply_dict = NULL; return 0; }
int HTTPConnectionSendResponse(void *http) { (void)http; stub.replies++; return 0; }
int HTTPConnectionSendSimpleResponse(void *http, int status, const char *type, const void *body, size_t n)
{
    (void)http;
    stub.reply_status = status; stub.reply_dict = NULL;
    if (type && !strcmp(type, "application/x-apple-binary-plist") && n == sizeof(void *)) memcpy(&stub.reply_dict, body, n);
    stub.replies++;
    return 0;
}
int ServerSocketOpen(int family, int type, int proto, int port, int *out_port, int rcvbuf, int *out_sock)
{
    struct sockaddr_in a; socklen_t n = sizeof(a);
    int s = socket(AF_INET, type, proto);
    (void)family; (void)rcvbuf;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof(a)) || listen(s, 1) || getsockname(s, (struct sockaddr *)&a, &n)) return -1;
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
    stub.real_port = ntohs(a.sin_port);
    *out_port = port < 0 ? -port : port;       /* the unit would get the asked port */
    *out_sock = s;
    return 0;
}
uint64_t UpTicks(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
uint64_t MillisecondsToUpTicks(uint64_t ms) { return ms * 1000000ull; }
void AirTunesClock_GetSynchronizedTimeNearUpTicks(void *clock, uint32_t *out, uint64_t ticks)
{ (void)clock; out[0] = 1000; out[1] = 0; memcpy(out + 2, &ticks, 8); }

int AudioStreamPrepare(void *stream)
{ (void)stream; pthread_mutex_lock(&m); stub.prepare_calls++; stub.device_open_at_prepare = stub.nv_open; pthread_mutex_unlock(&m); return 0; }
void AudioStreamStop(void *stream, unsigned char drain) { (void)stream; (void)drain; stub.stop_calls++; }

static int handle;
int nvaudio_pcm_open(void **h, const char *name)
{
    pthread_mutex_lock(&m);
    strncpy(stub.nv_name, name, sizeof(stub.nv_name) - 1);
    stub.nv_open++; stub.nv_opens++;
    stub.nv_channels = 2; stub.nv_rate = 44100; stub.nv_bytes = 2; stub.nv_mask = 0;
    pthread_mutex_unlock(&m);
    *h = &handle;
    return 0;
}
int nvaudio_pcm_close(void *h) { (void)h; pthread_mutex_lock(&m); stub.nv_open--; stub.nv_closes++; pthread_mutex_unlock(&m); return 0; }
int nvaudio_set_pcm_info(void *h, const uint32_t *want)
{
    (void)h;
    if ((int)want[2] > stub.nv_max_channels) return 22;
    stub.nv_rate = want[0]; stub.nv_bytes = want[1]; stub.nv_channels = want[2];
    return 0;
}
int nvaudio_pcm_info(void *h, uint32_t *info)
{ (void)h; info[0] = 1024; info[1] = stub.nv_bytes; info[2] = stub.nv_channels; info[4] = stub.nv_rate; ((uint8_t *)info)[20] = 1; return 0; }
int nvaudio_create_metadata(void *h, const uint8_t *meta, uint8_t *out)
{ (void)h; stub.nv_mask = meta[1]; memcpy(&stub.nv_meta_rate, meta + 8, 4); memset(out, 0xab, 8); return 0; }
int nvaudio_pcm_write(void *h, const void *buf, uint32_t bytes, void *header, int flag)
{
    (void)h; (void)header;
    if (flag != 1 || bytes != 1024u * stub.nv_channels * 2u) return 5;
    pthread_mutex_lock(&m);
    memcpy(stub.nv_first, buf, sizeof(stub.nv_first));
    stub.nv_writes++;
    pthread_mutex_unlock(&m);
    usleep(1000);
    return 0;
}
void stub_type_cb(int type, void *ctx) __asm__("_ZN3dio11CDIOManager19s_audioTypeCallbackEiPv");
void stub_type_cb(int type, void *ctx) { (void)ctx; stub.type_calls++; stub.type_last = type; }
void stub_down_cb(void *ctx) __asm__("_ZN3dio11CDIOManager23s_audioTornDownCallbackEPv");
void stub_down_cb(void *ctx) { (void)ctx; stub.down_calls++; }

/* AAC decoder double: 1024 stereo frames of +1000 / -1000. */
void *cp_nvaac_create(unsigned rate, unsigned channels) { return stub.no_aac || rate != 48000 || channels != 2 ? NULL : malloc(4); }
void cp_nvaac_reset(void *d) { (void)d; }
void cp_nvaac_destroy(void *d) { free(d); }
int cp_nvaac_decode(void *d, const void *au, size_t n, int16_t *pcm, size_t samples, unsigned *frames)
{
    unsigned i; (void)au;
    if (!d || !n || samples < 2048) return -1;
    for (i = 0; i < 1024; ++i) { pcm[i * 2] = 1000; pcm[i * 2 + 1] = -1000; }
    *frames = 1024;
    return 0;
}
