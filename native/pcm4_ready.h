#ifndef PCM4_READY_H
#define PCM4_READY_H
#include <stdint.h>
/* One stable RAM heartbeat; legacy .next is removed during withdrawal. */
struct pcm4_ready { char path[512]; int heartbeat_error; };
int pcm4_ready_init(struct pcm4_ready *, const char *absolute_path);
/* frames==0 withdraws; positive counters must fit Java signed long.
 * Transient heartbeat I/O errors are logged and retried without stopping video. */
int pcm4_ready_publish(void *, uint64_t generation, uint64_t frames);
#endif
