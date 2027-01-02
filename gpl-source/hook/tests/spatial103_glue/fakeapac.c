/* Stand-in for the optional decoder library: same function table, no codec.
 * cookie[0] is the channel count; every frame carries fixed channel values
 * in the decoder's own order so the test can check the fold and the order. */
#include "audio/apac_bridge.h"
#include <stdlib.h>
#include <string.h>
struct spa_apac_decoder { uint32_t channels; };
static int create(const uint8_t *cookie, size_t n, spa_apac_decoder_t **out, uint32_t *ch, uint32_t *fl, uint32_t *sr)
{
    spa_apac_decoder_t *d;
    if (!cookie || !n || (cookie[0] != 8 && cookie[0] != 6 && cookie[0] != 2)) return SPA_APAC_ERR_COOKIE;
    d = malloc(sizeof(*d)); d->channels = cookie[0];
    *out = d; *ch = d->channels; *fl = 1024; *sr = 48000;
    return SPA_APAC_OK;
}
static int decode_f32(spa_apac_decoder_t *d, const uint8_t *p, size_t n, float *out, size_t cap, uint32_t *frames)
{
    static const float v8[8] = { 0.10f, 0.20f, 0.30f, 0.40f, 0.50f, 0.60f, 0.20f, 0.40f };   /* L R C LFE Ls Rs TFL TFR */
    static const float v6[6] = { 0.30f, 0.10f, 0.20f, 0.50f, 0.60f, 0.40f };                 /* C L R Ls Rs LFE */
    static const float v2[2] = { 0.25f, -0.25f };
    const float *v = d->channels == 8 ? v8 : d->channels == 6 ? v6 : v2;
    uint32_t i, c;
    (void)p;
    if (!n) { *frames = 0; return SPA_APAC_OK; }
    if (cap < 1024u * d->channels) return SPA_APAC_ERR_OUTPUT_SPACE;
    for (i = 0; i < 1024; ++i) for (c = 0; c < d->channels; ++c) out[i * d->channels + c] = v[c];
    *frames = 1024;
    return SPA_APAC_OK;
}
static int decode_s16(spa_apac_decoder_t *d, const uint8_t *p, size_t n, int16_t *out, size_t cap, uint32_t *frames)
{ (void)d; (void)p; (void)n; (void)out; (void)cap; *frames = 0; return SPA_APAC_ERR_DECODE; }
static void reset(spa_apac_decoder_t *d) { (void)d; }
static void destroy(spa_apac_decoder_t *d) { free(d); }
static int get_info(const spa_apac_decoder_t *d, spa_apac_stream_info_t *info)
{
    memset(info, 0, sizeof(*info));
    info->channels = d->channels; info->frameLength = 1024; info->sampleRate = 48000;
    info->channelLayoutTag = d->channels == 8 ? 0x00c20008u : d->channels == 6 ? 0x007c0006u : 0;
    return SPA_APAC_OK;
}
int spa_apac_codec_get_api(uint32_t version, spa_apac_codec_api_t *api, size_t size)
{
    if (version != SPA_APAC_CODEC_ABI_VERSION || size != sizeof(*api)) return SPA_APAC_ERR_ARGS;
    api->structSize = sizeof(*api); api->abiVersion = SPA_APAC_CODEC_ABI_VERSION;
    api->create = create; api->decodeS16 = decode_s16; api->decodeF32 = decode_f32;
    api->reset = reset; api->destroy = destroy; api->getInfo = get_info;
    return SPA_APAC_OK;
}
