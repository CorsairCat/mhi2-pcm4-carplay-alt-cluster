#include "../hook/wireless/voice_rates.h"
#include <assert.h>
#include <stdio.h>
#define ALL (CP_VOICE_OPUS_16K | CP_VOICE_OPUS_24K | CP_VOICE_OPUS_48K)
int main(void)
{
    /* stock PCM4 libairplay input 0x10 -> Opus 16 kHz only */
    assert(cp_voice_opus_for_stock(0x10, ALL) == CP_VOICE_OPUS_16K);
    /* patched 24 kHz voice (0x40) -> Opus 24 kHz */
    assert(cp_voice_opus_for_stock(0x40, ALL) == CP_VOICE_OPUS_24K);
    /* 48 kHz stereo/mono -> Opus 48 kHz */
    assert(cp_voice_opus_for_stock(0x8000, ALL) == CP_VOICE_OPUS_48K);
    assert(cp_voice_opus_for_stock(0x4000 | 0x10, ALL) == (CP_VOICE_OPUS_48K | CP_VOICE_OPUS_16K));
    /* repeated /info pass: an Opus mask stays itself */
    assert(cp_voice_opus_for_stock(CP_VOICE_OPUS_16K, ALL) == CP_VOICE_OPUS_16K);
    /* rates without an Opus equivalent (8, 32, 44.1 kHz) -> none */
    assert(cp_voice_opus_for_stock(0x4 | 0x100 | 0x400, ALL) == 0);
    /* only rates the codec provides */
    assert(cp_voice_opus_for_stock(0x10, CP_VOICE_OPUS_24K) == 0);
    puts("voice_rates_test: OK");
    return 0;
}
