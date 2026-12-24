/*
 * pcm4_alt_bridge - paired stream-111 crypto for the PCM4 Alt Screen hook.
 *
 * Wired PCM4 sessions authenticate with the legacy MFi-SAP envelope, so
 * libpcm4-carplay.so captures the 16-byte AES master from SetSecurityInfo and
 * runs AES-CTR on stream 111 itself. Wireless sessions are HomeKit-paired:
 * SetSecurityInfo never carries a key, and cp_media_prepare already derived a
 * per-stream ChaCha20-Poly1305 key for 111 ("DataStream-Salt<id>"). This file
 * lends that key to the PCM4 receiver without letting it leave this library:
 * the caller only ever holds an opaque context.
 *
 * Contract (resolved with dlsym(RTLD_DEFAULT) by libpcm4-carplay.so):
 *   cp_pcm4_alt_claim    once per stream-111 SETUP, after the phone's request
 *                        has been admitted; consumes the slot (one claim only).
 *   cp_pcm4_alt_open     per opcode-0 frame, in arrival order; body is
 *                        decrypted in place and *length shrinks by the tag.
 *   cp_pcm4_alt_release  wipes and frees; NULL is accepted.
 * A failed open poisons the context: the stream must be torn down, exactly as
 * the Audi wireless alt receiver does.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "media.h"
#include "pairing.h"
#include "paired_screen_crypto.h"
#include "../framework/common.h"

#define BRIDGE_MAGIC 0x50344131u /* "P4A1" */

struct cp_pcm4_alt {
    uint32_t magic;
    uint8_t key[32];
    cp_screen_crypto state;
};

static void wipe(void *p, size_t n)
{
    volatile uint8_t *b = (volatile uint8_t *)p;
    while (n--) *b++ = 0;
}

__attribute__((visibility("default")))
int cp_pcm4_alt_claim(void *session, uint64_t connection_id, void **out)
{
    struct cp_pcm4_alt *ctx;
    int err;
    if (!out) return kParamErr;
    *out = NULL;
    if (!session || !connection_id) return kParamErr;
    if (!cp_dio_owner_is_wireless()) return kUnsupportedErr;
    ctx = (struct cp_pcm4_alt *)calloc(1, sizeof(*ctx));
    if (!ctx) return kNoMemoryErr;
    err = cp_media_alt_claim(session, connection_id, ctx->key);
    if (err) {
        wipe(ctx, sizeof(*ctx));
        free(ctx);
        return err;
    }
    ctx->magic = BRIDGE_MAGIC;
    *out = ctx;
    return 0;
}

__attribute__((visibility("default")))
int cp_pcm4_alt_open(void *opaque, const uint8_t header[128], uint8_t *body, uint32_t *length)
{
    struct cp_pcm4_alt *ctx = (struct cp_pcm4_alt *)opaque;
    if (!ctx || ctx->magic != BRIDGE_MAGIC) return kParamErr;
    return cp_screen_open(&ctx->state, ctx->key, header, body, length, cp_pair_open);
}

__attribute__((visibility("default")))
void cp_pcm4_alt_release(void *opaque)
{
    struct cp_pcm4_alt *ctx = (struct cp_pcm4_alt *)opaque;
    if (!ctx || ctx->magic != BRIDGE_MAGIC) return;
    wipe(ctx, sizeof(*ctx));
    free(ctx);
}
