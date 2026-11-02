#define _POSIX_C_SOURCE 200809L
/* Synthetic host library only. No vendor code or hardware calls. */
#include "pcm4_mu1476_display.h"
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <stdio.h>
static int object;
static void event(const char *name)
{
    const char *path=getenv("PCM4_MOCK_EVENTS");FILE *f;
    if(path && (f=fopen(path,"a"))){fprintf(f,"%s\n",name);fclose(f);}
}
int NvSSVideoOpen(void **out, const struct pcm4_nv_open *params)
{
    if (!out || params->stream_type != 0) return -9;
    event("open");
    *out = &object;
    return 0;
}
int NvSSVideoStreamConfigure(void *handle, const struct pcm4_nv_config *config)
{ return handle == &object && config->width == 448 ? 0 : -9; }
int NvSSVideoGetAttribs(void *handle, void *attributes)
{ (void)handle; memset(attributes, 0, 64); return 0; }
int NvSSVideoSetAttribs(void *handle, const void *attributes)
{
    const unsigned char *p = attributes;
    if (handle != &object) return -9;
    return (p[8] == 1 || (p[60] == 1 && p[61] <= 1)) ? 0 : -9;
}
int NvSSVideoDecode(void *handle, const struct pcm4_nv_input *input, int flags)
{ (void)handle; (void)flags;
  event("decode");
  if(getenv("PCM4_MOCK_DECODE_HANG"))for(;;){struct timespec delay={1,0};nanosleep(&delay,NULL);}
  return input->length ? 0 : -9; }
#ifndef PCM4_MOCK_MISSING_CLOSE
int NvSSVideoClose(void *handle) { event("close");return handle == &object ? 0 : -9; }
#endif
