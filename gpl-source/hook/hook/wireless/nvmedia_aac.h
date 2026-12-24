#ifndef CP_WIRELESS_NVMEDIA_AAC_H
#define CP_WIRELESS_NVMEDIA_AAC_H
#include <stddef.h>
#include <stdint.h>

/* AAC-LC stereo decode via the PCM's libnvmedia_audio.so (see nvmedia_aac.c).
 * Used only when the Cinemo backend is unavailable. */
typedef struct cp_nvaac cp_nvaac;
cp_nvaac *cp_nvaac_create(unsigned rate, unsigned channels);
void cp_nvaac_reset(cp_nvaac *decoder);
void cp_nvaac_destroy(cp_nvaac *decoder);
int cp_nvaac_decode(cp_nvaac *decoder, const void *au, size_t length,
                    int16_t *pcm, size_t samples, unsigned *frames);
#endif
