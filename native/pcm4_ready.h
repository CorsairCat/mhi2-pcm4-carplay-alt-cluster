#ifndef PCM4_READY_H
#define PCM4_READY_H
#include <stdint.h>
/* Two frame-driven RAM slots: path and path.next. A replacement is written
 * while the other complete snapshot remains readable. */
struct pcm4_ready { char path[512]; unsigned sequence; uint64_t generation; };
int pcm4_ready_init(struct pcm4_ready *, const char *absolute_path);
/* frames==0 withdraws; positive values must fit Java signed long. */
int pcm4_ready_publish(void *, uint64_t generation, uint64_t frames);
#endif
