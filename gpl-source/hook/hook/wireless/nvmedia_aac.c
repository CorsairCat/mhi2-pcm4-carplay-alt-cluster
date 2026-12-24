/* nvmedia_aac.c — AAC-LC for wireless media type 102 through the PCM's own
 * NVIDIA decoder, /mnt/app/root/lib-target/libnvmedia_audio.so.
 *
 * PCM4 firmware (CN MU0815, US MU1476) ships no Cinemo/libNmeSDK, so the
 * aac_bridge.c backend can never resolve. The stock Android Auto receiver
 * (eso/bin/apps/gal, gal::CNvMediaAudioDecoder) decodes AAC-LC with this
 * library; dio_manager already maps its only extra dependency, libnvos.so.
 *
 * ABI recovered from libnvmedia_audio.so (K0816) and gal's call sites:
 *   void *NvMediaAudioDecoderCreate(int codec)            codec 4 = AAC
 *   int   NvMediaAudioDecoderConfigSet(void *h, void *cfg) 0 = ok
 *   int   NvMediaAudioDecoderDecode(void *h, const void *in, uint32_t *inBytes,
 *                                   void *out, uint32_t *outBytes, void *cfgOut)
 *         *outBytes in: capacity (>= 49152), out: PCM bytes; one AU per call
 *   void  NvMediaAudioDecoderFlush(void *h)   leaves the codec needing ConfigSet
 *   void  NvMediaAudioDecoderDestroy(void *h)
 * Config (100 bytes, zeroed, raw AUs): +40 object type, +44 = 64 (as gal),
 * +48 sampling index, +64 channel configuration, +96 = 0 (raw, not ADTS).
 * ConfigGet output: +0 channels, +4 sample rate.
 *
 * Every create proves the library with one silent AAC-LC stereo AU before
 * AAC is advertised, and learns the PCM sample width from it. */
#include "nvmedia_aac.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NV_CODEC_AAC      4
#define NV_CONFIG_BYTES   100
#define NV_OUT_BYTES      49152u
#define NV_IN_MAX         6144u
#define NV_FRAMES         1024u

typedef void *(*nv_create_t)(int);
typedef int (*nv_config_t)(void *, void *);
typedef int (*nv_decode_t)(void *, const void *, uint32_t *, void *, uint32_t *, void *);
typedef void (*nv_void_t)(void *);

static struct {
    int ok;
    nv_create_t create;
    nv_config_t configSet, configGet;
    nv_decode_t decode;
    nv_void_t flush, destroy;
} g_nv;

struct cp_nvaac {
    void *handle;
    unsigned rate, channels, bytesPerSample;
    uint32_t config[NV_CONFIG_BYTES / 4];
    uint32_t out[NV_OUT_BYTES / 4];
};

static void nv_note(const char *fmt, ...)
{
    va_list args;
    fprintf(stderr, "[dio-aac] pid=%ld ", (long)getpid());
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}

static void nv_resolve_once(void)
{
    static const char *const names[] = {
        "libnvmedia_audio.so", "/mnt/app/root/lib-target/libnvmedia_audio.so"
    };
    void *lib = 0;
    unsigned i;
    const char *error = 0;
    for (i = 0; i < sizeof(names) / sizeof(names[0]) && !lib; ++i) {
        lib = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
        if (!lib) error = dlerror();
    }
    if (!lib) { nv_note("nvmedia AAC unavailable: %s", error ? error : "dlopen failed"); return; }
    g_nv.create    = (nv_create_t)dlsym(lib, "NvMediaAudioDecoderCreate");
    g_nv.configSet = (nv_config_t)dlsym(lib, "NvMediaAudioDecoderConfigSet");
    g_nv.configGet = (nv_config_t)dlsym(lib, "NvMediaAudioDecoderConfigGet");
    g_nv.decode    = (nv_decode_t)dlsym(lib, "NvMediaAudioDecoderDecode");
    g_nv.flush     = (nv_void_t)dlsym(lib, "NvMediaAudioDecoderFlush");
    g_nv.destroy   = (nv_void_t)dlsym(lib, "NvMediaAudioDecoderDestroy");
    g_nv.ok = g_nv.create && g_nv.configSet && g_nv.decode && g_nv.flush && g_nv.destroy;
    if (!g_nv.ok) nv_note("nvmedia AAC unavailable: missing decoder symbol");
    /* The library stays loaded for the life of dio_manager. */
}

static int nv_resolve(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, nv_resolve_once);
    return g_nv.ok;
}

static int nv_configure(cp_nvaac *d)
{
    return g_nv.configSet(d->handle, d->config) == 0 ? 0 : -1;
}

/* One AU in, raw decoder bytes out. */
static int nv_decode_raw(cp_nvaac *d, const void *au, size_t length, uint32_t *bytes)
{
    uint32_t in = (uint32_t)length, out = NV_OUT_BYTES;
    *bytes = 0;
    if (!length || length > NV_IN_MAX) return -1;
    if (g_nv.decode(d->handle, au, &in, d->out, &out, NULL) != 0) return -1;
    if (out > NV_OUT_BYTES) return -1;
    *bytes = out;
    return 0;
}

void cp_nvaac_reset(cp_nvaac *d)
{
    if (!d || !d->handle) return;
    g_nv.flush(d->handle);
    (void)nv_configure(d);   /* Flush re-arms "first config"; restore raw AAC-LC */
}

void cp_nvaac_destroy(cp_nvaac *d)
{
    if (!d) return;
    if (d->handle) { g_nv.flush(d->handle); g_nv.destroy(d->handle); }
    free(d);
}

cp_nvaac *cp_nvaac_create(unsigned rate, unsigned channels)
{
    /* Silent AAC-LC stereo access unit (raw, no ADTS), produced by ffmpeg. */
    static const uint8_t kSilentStereo[] = { 0x21, 0x10, 0x04, 0x60, 0x8c, 0x1c };
    static int reported;
    cp_nvaac *d;
    uint32_t bytes = 0, cfg[NV_CONFIG_BYTES / 4];
    unsigned sfi, attempt;

    if (channels != 2 || (rate != 44100 && rate != 48000) || !nv_resolve()) return NULL;
    sfi = rate == 48000 ? 3u : 4u;
    d = (cp_nvaac *)calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->rate = rate;
    d->channels = channels;
    d->config[10] = 2;          /* +40 audio object type: AAC-LC */
    d->config[11] = 64;         /* +44 as gal::CNvMediaAudioDecoder sets it */
    d->config[12] = sfi;        /* +48 sampling frequency index */
    d->config[16] = channels;   /* +64 channel configuration */
    d->handle = g_nv.create(NV_CODEC_AAC);
    if (!d->handle) {
        if (!reported) { reported = 1; nv_note("nvmedia AAC create failed rate=%u ch=%u", rate, channels); }
        free(d);
        return NULL;
    }
    if (nv_configure(d)) {
        if (!reported) { reported = 1; nv_note("nvmedia AAC config rejected rate=%u ch=%u", rate, channels); }
        cp_nvaac_destroy(d);
        return NULL;
    }
    /* Self-test: the decoder may hold back its first frame, so allow two. */
    for (attempt = 0; attempt < 2 && !bytes; ++attempt)
        if (nv_decode_raw(d, kSilentStereo, sizeof(kSilentStereo), &bytes)) bytes = 0;
    if (bytes == NV_FRAMES * channels * 2) d->bytesPerSample = 2;
    else if (bytes == NV_FRAMES * channels * 4) d->bytesPerSample = 4;
    if (!d->bytesPerSample) {
        if (!reported) { reported = 1; nv_note("nvmedia AAC self-test failed rate=%u bytes=%u", rate, (unsigned)bytes); }
        cp_nvaac_destroy(d);
        return NULL;
    }
    memset(cfg, 0, sizeof(cfg));
    if (g_nv.configGet && g_nv.configGet(d->handle, cfg) == 0 &&
        ((cfg[0] && cfg[0] != channels) || (cfg[1] && cfg[1] != rate))) {
        /* Diagnostic only: the PCM byte count above already proved the geometry. */
        if (!reported) { reported = 1; nv_note("nvmedia AAC reports ch=%u rate=%u", (unsigned)cfg[0], (unsigned)cfg[1]); }
    }
    cp_nvaac_reset(d);
    {
        static unsigned announced;
        unsigned bit = rate == 48000 ? 2u : 1u;
        if (!(announced & bit)) {
            announced |= bit;
            nv_note("nvmedia AAC-LC ready rate=%u bytesPerSample=%u", rate, d->bytesPerSample);
        }
    }
    return d;
}

int cp_nvaac_decode(cp_nvaac *d, const void *au, size_t length,
                    int16_t *pcm, size_t samples, unsigned *frames)
{
    uint32_t bytes = 0, count, i;
    if (frames) *frames = 0;
    if (!d || !au || !pcm || !frames) return -1;
    if (nv_decode_raw(d, au, length, &bytes)) {
        cp_nvaac_reset(d);
        return -1;
    }
    if (bytes % (d->channels * d->bytesPerSample)) return -1;
    count = bytes / d->bytesPerSample;            /* interleaved samples */
    if (count > samples) return -1;
    if (d->bytesPerSample == 2) {
        memcpy(pcm, d->out, (size_t)count * 2);
    } else {
        const int32_t *s = (const int32_t *)d->out;
        for (i = 0; i < count; ++i) pcm[i] = (int16_t)(s[i] >> 16);
    }
    *frames = count / d->channels;
    return 0;
}
