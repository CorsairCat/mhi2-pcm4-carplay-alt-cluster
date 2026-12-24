/* Wireless voice (duplex MainAudio 100) must use a rate the stock voice path
 * runs at. Stock libairplay offers PCM input 0x10 (16 kHz mono) on PCM4; iOS
 * negotiates the duplex telephony / Siri format from audioInputFormats for both
 * directions, and the hook then opens the stock microphone and phone paths at
 * the Opus rate (cp_wireless_audio_asbd). Offering every Opus rate let the phone
 * pick 24 or 48 kHz on a 16 kHz path: recorded voice sounded wrong.
 * Map each stock PCM rate to the Opus format at the same rate; an already
 * normalized Opus mask (repeated /info pass) maps to itself. */
#ifndef PCM4_VOICE_RATES_H
#define PCM4_VOICE_RATES_H
#include <stdint.h>

#define CP_VOICE_OPUS_16K (UINT64_C(1) << 28)
#define CP_VOICE_OPUS_24K (UINT64_C(1) << 29)
#define CP_VOICE_OPUS_48K (UINT64_C(1) << 30)

static inline uint64_t cp_voice_opus_for_stock(uint64_t stock, uint64_t available)
{
    uint64_t opus = stock & (CP_VOICE_OPUS_16K | CP_VOICE_OPUS_24K | CP_VOICE_OPUS_48K);
    if (stock & ((UINT64_C(1) << 4) | (UINT64_C(1) << 5)))   opus |= CP_VOICE_OPUS_16K;
    if (stock & ((UINT64_C(1) << 6) | (UINT64_C(1) << 7)))   opus |= CP_VOICE_OPUS_24K;
    if (stock & ((UINT64_C(1) << 14) | (UINT64_C(1) << 15))) opus |= CP_VOICE_OPUS_48K;
    return opus & available;
}
#endif
