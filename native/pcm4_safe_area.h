/* Bounded calibration configuration. No allocations or polling threads. */
#ifndef PCM4_SAFE_AREA_H
#define PCM4_SAFE_AREA_H
#include <sys/stat.h>
struct pcm4_safe_geometry { unsigned x,y,w,h; int source; };
static struct pcm4_safe_geometry pcm4_safe_default(void)
{
    struct pcm4_safe_geometry g={PCM4_CFG_SAFE_X,PCM4_CFG_SAFE_Y,PCM4_CFG_SAFE_W,PCM4_CFG_SAFE_H,0};return g;
}
static int pcm4_safe_valid(const struct pcm4_safe_geometry *g)
{
#ifndef PCM4_JP_POG24
    unsigned i,j;int x,y,r=PCM4_CFG_WIDTH;
#endif
    if(!g->w || !g->h || g->x>PCM4_CFG_WIDTH || g->y>PCM4_CFG_HEIGHT ||
       g->w>PCM4_CFG_WIDTH-g->x || g->h>PCM4_CFG_HEIGHT-g->y)return 0;
#ifndef PCM4_JP_POG24
    /* Doubled coordinates avoid floating point, including odd-size rectangles. */
    for(i=0;i<2;i++)for(j=0;j<2;j++) {
        x=2*(int)(g->x+i*g->w)-r;y=2*(int)(g->y+j*g->h)-r;
        if(x*x+y*y>r*r)return 0;
    }
#endif
    return 1;
}
static int pcm4_safe_parse(const char *text,struct pcm4_safe_geometry *g)
{
    unsigned v[4],i,n;const char *p=text;
    if(strncmp(p,"PCM4SAFE1\n",10))return 0;p+=10;
    for(i=0;i<4;i++) {
        v[i]=0;n=0;
        while(*p>='0' && *p<='9') {
            if(++n>(PCM4_CFG_WIDTH>=1000 ? 4u : 3u))return 0;
            v[i]=v[i]*10+(unsigned)(*p++-'0');
        }
        if(!n || *p++!=(i==3?'\n':' '))return 0;
    }
    if(strcmp(p,"END1\n"))return 0;
    g->x=v[0];g->y=v[1];g->w=v[2];g->h=v[3];g->source=1;
    return pcm4_safe_valid(g);
}
static const char *pcm4_safe_config_path(void)
{
#ifdef PCM4_HOST_TEST
    return getenv("PCM4_TEST_SAFE_CONFIG");
#else
    return "/mnt/app/root/pcm4-projection/safe-area.conf";
#endif
}
static struct pcm4_safe_geometry pcm4_safe_load(void)
{
    struct pcm4_safe_geometry fallback=pcm4_safe_default(),parsed;struct stat st;
    const char *path=pcm4_safe_config_path();char b[96];ssize_t n;int fd;
    if(!path)return fallback;
    fd=open(path,O_RDONLY|O_NONBLOCK);
    if(fd<0){if(errno!=ENOENT)fallback.source=2;return fallback;}
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size>=(off_t)sizeof(b)) {
        close(fd);fallback.source=2;return fallback;
    }
    n=read(fd,b,sizeof(b)-1);close(fd);
    if(n!=st.st_size || n<=0 || memchr(b,0,(size_t)n)){fallback.source=2;return fallback;}
    b[n]=0;if(!pcm4_safe_parse(b,&parsed)){fallback.source=2;return fallback;}return parsed;
}
static void pcm4_safe_report(const struct pcm4_safe_geometry *g)
{
    char b[160];int fd,n;const char *path;
#ifdef PCM4_HOST_TEST
    path=getenv("PCM4_TEST_SAFE_ACTIVE");if(!path)return;
#else
    path="/tmp/pcm4-safe-area-active";
#endif
    n=snprintf(b,sizeof(b),"PCM4SAFEACTIVE1\npid=%ld\n%u %u %u %u\nsource=%s\nEND1\n",(long)getpid(),g->x,g->y,g->w,g->h,
               g->source==1?"config":g->source==2?"invalid-config-fallback":"compiled-default");
    fd=open(path,O_WRONLY|O_CREAT|O_TRUNC|O_NONBLOCK,0644);
    if(fd>=0){if(n>0 && n<(int)sizeof(b))(void)write(fd,b,(size_t)n);close(fd);}
}
#endif
