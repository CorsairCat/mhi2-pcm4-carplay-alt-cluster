/* 0.7.7 (Cayenne 958 HD): the phone is asked for 480x512 with the safe area
 * 112,50 256x412, and the renderer decodes 480x512 and draws it into the same
 * 0,0,240x256 window: the NVIDIA video mixer (NvSS) scales it by 1/2. The
 * notes below describe the 240x256 raster of 0.6.9-0.7.6.
 * Keep the declarations of this header as they are: GCC numbers the
 * renderer's static locals by declaration count, and native/build-shipped.sh
 * checks the rebuilt renderer byte for byte against the released one.
 *
 * Cluster profile switch. standard (default): the unchanged 448x448 cluster
 * stream on the full LVDS output. cayenne (opt-in, Cayenne 958.2 retrofit):
 * the stock HMI's Cayenne variant (DisplayController, mapped car type 9) crops
 * the kombi map into 0,0,240,257 of the same output; CarPlay is advertised as
 * 240x256 (15x16 macroblocks, no H.264 crop) with the legacy Cayenne visible
 * area and drawn 1:1 at 0,0,240,256: one row short of the stock target.
 * The setting lives in the PCM settings database (own key, Stage6Settings);
 * the HMI publishes it to /tmp/pcm4-cluster-profile at boot and on change.
 * Absent or invalid configuration selects standard. Bounded read only. */
#ifndef PCM4_CLUSTER_DISPLAY_H
#define PCM4_CLUSTER_DISPLAY_H
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PCM4_CLUSTER_STANDARD 0u
#define PCM4_CLUSTER_CAYENNE 1u
#define PCM4_CLUSTER_CANVAS 448u
/* The 958 window on the cluster output (renderer destination). */
#define PCM4_CAYENNE_WIDTH 240u
#define PCM4_CAYENNE_HEIGHT 256u
/* 0.7.7: the stream the phone is asked for and the renderer decodes, twice the
 * window (0.6.9-0.7.6: 240x256, drawn 1:1). Safe area in stream pixels: the
 * 0.6.12 window-scale 56,25 128x206 doubled (0.6.9-0.6.11: 32,17 186x211). */
#define PCM4_CAYENNE_STREAM_WIDTH 480u
#define PCM4_CAYENNE_STREAM_HEIGHT 512u
#define PCM4_CAYENNE_SAFE_X 112u
#define PCM4_CAYENNE_SAFE_Y 50u
#define PCM4_CAYENNE_SAFE_W 256u
#define PCM4_CAYENNE_SAFE_H 412u

/* source: 0 absent, 1 valid config, 2 invalid config (standard). */
struct pcm4_cluster_profile { unsigned profile; int source; };

static inline struct pcm4_cluster_profile pcm4_cluster_standard(int source)
{
    struct pcm4_cluster_profile c={PCM4_CLUSTER_STANDARD,0};c.source=source;return c;
}
static inline int pcm4_cluster_parse(const char *text,struct pcm4_cluster_profile *c)
{
    if(!strcmp(text,"PCM4PROFILE1\ncluster_profile=standard\nEND1\n")){c->profile=PCM4_CLUSTER_STANDARD;c->source=1;return 1;}
#ifndef PCM4_JP_POG24
    if(!strcmp(text,"PCM4PROFILE1\ncluster_profile=cayenne\nEND1\n")){c->profile=PCM4_CLUSTER_CAYENNE;c->source=1;return 1;}
#endif
    return 0;
}
static inline const char *pcm4_cluster_path(void)
{
#ifdef PCM4_HOST_TEST
    return getenv("PCM4_TEST_CLUSTER_PROFILE");
#else
    return "/tmp/pcm4-cluster-profile";
#endif
}
static inline struct pcm4_cluster_profile pcm4_cluster_load(void)
{
    struct pcm4_cluster_profile parsed;struct stat st;
    const char *path=pcm4_cluster_path();char b[96];ssize_t n;int fd;
    if(!path)return pcm4_cluster_standard(0);
    fd=open(path,O_RDONLY|O_NONBLOCK);
    if(fd<0)return pcm4_cluster_standard(errno==ENOENT?0:2);
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size>=(off_t)sizeof(b)) {
        close(fd);return pcm4_cluster_standard(2);
    }
    n=read(fd,b,sizeof(b)-1);close(fd);
    if(n!=st.st_size || n<=0 || memchr(b,0,(size_t)n))return pcm4_cluster_standard(2);
    b[n]=0;
    if(!pcm4_cluster_parse(b,&parsed))return pcm4_cluster_standard(2);
    return parsed;
}
/* Physical size of a sub-raster at the full canvas pixel pitch. */
static inline unsigned pcm4_cluster_physical(unsigned full_mm,unsigned pixels)
{
    unsigned mm=(full_mm*pixels+PCM4_CLUSTER_CANVAS/2)/PCM4_CLUSTER_CANVAS;
    return full_mm && !mm?1:mm;
}
static inline void pcm4_cluster_report(const struct pcm4_cluster_profile *c)
{
    char b[160];int fd,n;const char *path;
#ifdef PCM4_HOST_TEST
    path=getenv("PCM4_TEST_CLUSTER_PROFILE_ACTIVE");if(!path)return;
#else
    path="/tmp/pcm4-cluster-profile-active";
#endif
    n=snprintf(b,sizeof(b),"PCM4PROFILEACTIVE1\npid=%ld\ncluster_profile=%s\nsource=%s\nEND1\n",(long)getpid(),
               c->profile==PCM4_CLUSTER_CAYENNE?"cayenne":"standard",
               c->source==1?"config":c->source==2?"invalid-config-fallback":"absent-default");
    fd=open(path,O_WRONLY|O_CREAT|O_TRUNC|O_NONBLOCK,0644);
    if(fd>=0){if(n>0 && n<(int)sizeof(b))(void)write(fd,b,(size_t)n);close(fd);}
}
#endif
