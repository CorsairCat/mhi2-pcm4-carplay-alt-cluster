#ifndef PCM4_ARM_HOOK_H
#define PCM4_ARM_HOOK_H
#include <stdint.h>
struct pcm4_arm_hook { void *entry,*replacement,*trampoline; uint32_t original[2]; unsigned installed; };
/* Startup-only installation. All expected entries must be preflighted first.
 * Zero-initialize each handle. Only the reviewed MU1476 prologues are accepted.
 * No running-process injection or thread suspension is implemented. */
int pcm4_arm_prepare(struct pcm4_arm_hook *,void *,void *,uint32_t,uint32_t);
int pcm4_arm_install(struct pcm4_arm_hook *);
int pcm4_arm_restore(struct pcm4_arm_hook *);
/* Release an uninstalled trampoline. Caller must ensure no calls are in flight. */
void pcm4_arm_discard(struct pcm4_arm_hook *);
#endif
