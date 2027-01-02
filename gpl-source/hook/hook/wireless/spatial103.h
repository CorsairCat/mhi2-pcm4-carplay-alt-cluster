/* spatial103.h - buffered media stream (type 103) for PCM4 wireless CarPlay.
 * Off unless the settings switch is on and the firmware profile is verified;
 * while off, every entry point below returns without touching anything.
 * See docs/SPATIAL_AUDIO_103.md. */
#ifndef CP_SPATIAL103_H
#define CP_SPATIAL103_H
#include "../framework/hook_framework.h"

/* Weak: a build without spatial103.c (HOOK_AUDIO=1 trees) leaves them absent
 * and every caller checks the address first. */
#define CP103_WEAK __attribute__((weak))
/* /info: appends the type-103 audio format entry (and, for the session that
 * negotiated the feature, the paired info key). Returns 1 when offered. */
int cp_spatial103_info(void *session, void *info) CP103_WEAK;
/* SETUP answer: the feature token on the control SETUP, the data port and
 * buffer size on a media SETUP that carries a type-103 descriptor. */
void cp_spatial103_setup_response(hook_setup_ctx_t *setup) CP103_WEAK;
/* Playback control requests on the paired control connection. Returns 1 when
 * the request was answered here (OSStatus in *result), 0 to let stock run. */
int cp_spatial103_request(void *http, void *message, void *session, int *result) CP103_WEAK;
/* request == NULL: the whole session ends. */
void cp_spatial103_teardown(void *session, void *request) CP103_WEAK;
#endif
