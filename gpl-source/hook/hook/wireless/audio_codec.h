#ifndef CP_WIRELESS_AUDIO_CODEC_H
#define CP_WIRELESS_AUDIO_CODEC_H
#include <stddef.h>
#include <stdint.h>

#define CP_AUDIO_AAC_44K (UINT64_C(1)<<22)
#define CP_AUDIO_AAC_48K (UINT64_C(1)<<23)
#define CP_AUDIO_AAC (CP_AUDIO_AAC_44K | CP_AUDIO_AAC_48K)
#define CP_AUDIO_OPUS ((UINT64_C(1)<<28) | (UINT64_C(1)<<29) | (UINT64_C(1)<<30))
#define CP_AUDIO_AU_MAX 1416u
#define CP_AUDIO_SAMPLES_MAX 2048u

/* This is PCM geometry, deliberately separate from Apple's ASBD ABI. */
typedef struct { unsigned rate, channels, frames; int opus; } cp_audio_geometry;
typedef struct cp_audio_codec cp_audio_codec;
int cp_audio_geometry_for(uint64_t format, cp_audio_geometry *geometry);
cp_audio_codec *cp_audio_codec_create(uint64_t format, int encoder);
void cp_audio_codec_destroy(cp_audio_codec *codec);
void cp_audio_codec_reset(cp_audio_codec *codec);
int cp_audio_codec_decode(cp_audio_codec *codec, const void *au, size_t length,
                         int16_t *pcm, size_t samples, unsigned *frames);
/* 0.8.6: Opus only. Fills `frames` lost frames (a multiple of 2.5 ms, at most
 * the PCM buffer): with the next packet given, from its in-band recovery data
 * (Opus FEC, plain concealment when it carries none); without, by plain
 * concealment. Returns 0 with *out_frames set, -1 otherwise (then silence). */
int cp_audio_codec_conceal(cp_audio_codec *codec, const void *next_au, size_t length,
                          unsigned frames, int16_t *pcm, size_t samples, unsigned *out_frames);
int cp_audio_codec_is_opus(const cp_audio_codec *codec);
int cp_audio_codec_encode(cp_audio_codec *codec, const int16_t *pcm, unsigned frames,
                         void *au, size_t capacity);
/* Probe the actual Cinemo plugin once, outside the loader lock. */
uint64_t cp_audio_codec_formats(void);
#endif
