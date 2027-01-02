#ifndef PCM4_VIDEO_OUTPUT_H
#define PCM4_VIDEO_OUTPUT_H
#include "audi_alt111/alt111.h"
#define PCM4_SCREEN_BODY_LIMIT (8u*1024u*1024u)
/* Dedicated output worker; begin/end are serialized by the hook lifecycle.
 * Queue/core calls never perform blocking network I/O. */
int pcm4_video_begin(uint64_t,void (*)(void));
void pcm4_video_end(void);
int pcm4_video_config(const void *,size_t);
int pcm4_video_submit(const void *,size_t);
#ifdef PCM4_JP_POG24
void pcm4_video_metrics(unsigned long long out[8]);
void pcm4_video_wireless(int paired);
#endif
void pcm4_video_snapshot(struct alt111_resync_snapshot *);
#endif
