#ifndef PCM4_COMMAND_H
#define PCM4_COMMAND_H
#include <stddef.h>
#include <stdint.h>
#include "audi_alt111/alt111.h"
/* Vehicle callbacks took 5--7.5s; keep a bounded margin for KEYFRAME only. */
#define PCM4_COMMAND_KEYFRAME_TIMEOUT_MS 10000u
#define PCM4_CLUSTER_MAP_CARD 0u
#define PCM4_CLUSTER_MAP_ONLY 1u
#define PCM4_CLUSTER_CARD_ONLY 2u
#define PCM4_CLUSTER_UNKNOWN 3u
/* A profile keeps the scene in bits 0--1 and independent tri-state options.
 * No option bit means leave the iPhone default unchanged. */
#define PCM4_CLUSTER_SCENE_MASK 3u
#define PCM4_CLUSTER_SPEED_ON 4u
#define PCM4_CLUSTER_SPEED_OFF 8u
#define PCM4_CLUSTER_ETA_ON 16u
#define PCM4_CLUSTER_ETA_OFF 32u
#define PCM4_CLUSTER_CARD_LEFT 64u
#define PCM4_CLUSTER_CARD_TOP 128u
#define PCM4_CLUSTER_CARD_RIGHT 192u
static inline int pcm4_cluster_profile_valid(unsigned value)
{
    return !(value & ~255u) && (value & PCM4_CLUSTER_SCENE_MASK)!=PCM4_CLUSTER_UNKNOWN &&
        (value & 12u)!=12u && (value & 48u)!=48u;
}
struct pcm4_command_ops {
    void *(*retain)(void *);
    void (*release)(void *);
    int (*dispatch)(void *,uintptr_t,unsigned,unsigned,unsigned);
    /* Optional bounded config read; called outside the lifecycle mutex. */
    unsigned (*layout)(void);
};
struct pcm4_command_status {
    unsigned queued,inflight,dispatching;
    unsigned dispatched,completed,dispatch_errors,completion_errors,timeouts,stale;
    unsigned shown,exhausted,last_type;
    unsigned layout_desired,layout_sent,layout_acknowledged;
};
/* Audi control core, serialized by one process-lifetime worker. OEM dispatch
 * occurs outside our mutex; lifecycle cancellation never waits on that call. */
int pcm4_command_start(const struct pcm4_command_ops *,uint64_t timeout_ms);
int pcm4_command_enqueue(void *session);
void pcm4_command_hide(void *session);
void pcm4_command_keyframe(void);
void pcm4_command_cancel(void *session);
void pcm4_command_release(void *session);
void pcm4_command_complete(uintptr_t token,int status);
void pcm4_command_get_status(struct pcm4_command_status *);
#endif
