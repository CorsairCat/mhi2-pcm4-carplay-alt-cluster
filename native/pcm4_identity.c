#include "pcm4_identity.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#if defined(PCM4_JP_POG24) && defined(PCM4_STAGE6_DB)
#include "pcm4_trace.h"
#define JP_RECEIVER_ID 1
#endif
struct sha {uint32_t h[8]; uint64_t n; unsigned used; unsigned char b[64];};
static uint32_t rotr(uint32_t x,unsigned n){return x>>n|x<<(32-n);}
static void block(struct sha *s)
{
    static const uint32_t k[64]={
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t w[64],a,b,c,d,e,f,g,h,t,u;unsigned i;
    for(i=0;i<16;i++) w[i]=(uint32_t)s->b[4*i]<<24|(uint32_t)s->b[4*i+1]<<16|(uint32_t)s->b[4*i+2]<<8|s->b[4*i+3];
    for(i=16;i<64;i++) w[i]=w[i-16]+(rotr(w[i-15],7)^rotr(w[i-15],18)^(w[i-15]>>3))+w[i-7]+(rotr(w[i-2],17)^rotr(w[i-2],19)^(w[i-2]>>10));
    a=s->h[0];b=s->h[1];c=s->h[2];d=s->h[3];e=s->h[4];f=s->h[5];g=s->h[6];h=s->h[7];
    for(i=0;i<64;i++){t=h+(rotr(e,6)^rotr(e,11)^rotr(e,25))+((e&f)^(~e&g))+k[i]+w[i];u=(rotr(a,2)^rotr(a,13)^rotr(a,22))+((a&b)^(a&c)^(b&c));h=g;g=f;f=e;e=d+t;d=c;c=b;b=a;a=t+u;}
    s->h[0]+=a;s->h[1]+=b;s->h[2]+=c;s->h[3]+=d;s->h[4]+=e;s->h[5]+=f;s->h[6]+=g;s->h[7]+=h;
}
static void update(struct sha *s,const unsigned char *p,size_t n)
{size_t z;s->n+=n;while(n){z=64-s->used;if(z>n)z=n;memcpy(s->b+s->used,p,z);s->used+=(unsigned)z;p+=z;n-=z;if(s->used==64){block(s);s->used=0;}}}
int pcm4_identity_digest(const char *path,char actual[65])
{
    struct sha s={{0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19},0,0,{0}};
#ifdef JP_RECEIVER_ID
    unsigned char pad[128]={0x80},length[8];unsigned i;uint64_t bits;
    /* QNX receiver constructor: keep stack use small and avoid stdio stream
     * allocation/locking in the loader. Verify all bytes, including EOF. */
    unsigned char data[512];struct stat st;ssize_t got;
    int fd,why=0;unsigned total=0;
    if(!path || !actual)return -1;
    pcm4_trace("jp-open",0,0);
    fd=open(path,O_RDONLY|O_NONBLOCK);
    if(fd<0){pcm4_trace("jp-open-error",errno,0);return -1;}
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size>8388608){
        pcm4_trace("jp-file-error",errno,0);close(fd);return -1;
    }
    pcm4_trace("jp-read",st.st_size,0);
    for(;;){
        got=read(fd,data,sizeof(data));
        if(got<0 && errno==EINTR)continue;
        if(got<0){why=errno?errno:EIO;break;}
        if(!got)break;
        if(total+(unsigned)got>(unsigned)st.st_size){why=EIO;break;}
        update(&s,data,(size_t)got);total+=(unsigned)got;
        if(total==512 || total%262144==0)pcm4_trace("jp-progress",total,0);
    }
    if(close(fd) && !why)why=errno?errno:EIO;
    if(why || total!=(unsigned)st.st_size){pcm4_trace("jp-read-error",total,why);return -1;}
    pcm4_trace("jp-read-ok",total,0);bits=s.n*8;
#else
    unsigned char data[4096],pad[128]={0x80},length[8];size_t n;unsigned i;uint64_t bits;FILE *f;
    if(!path || !actual)return -1;
    f=fopen(path,"rb");if(!f)return -1;
    while((n=fread(data,1,sizeof(data),f)))update(&s,data,n);
    if(ferror(f)){fclose(f);return -1;}fclose(f);bits=s.n*8;
#endif
    for(i=0;i<8;i++)length[7-i]=(unsigned char)(bits>>(8*i));
    update(&s,pad,s.used<56?56-s.used:120-s.used);update(&s,length,8);
#ifdef JP_RECEIVER_ID
    for(i=0;i<64;i++)actual[i]="0123456789abcdef"[(s.h[i/8]>>(28-4*(i%8)))&15];
    actual[64]=0;pcm4_trace("jp-digest-ok",total,0);
#else
    for(i=0;i<8;i++)snprintf(actual+8*i,9,"%08x",s.h[i]);
#endif
    return 0;
}
int pcm4_identity_file(const char *path,const char *expected)
{char actual[65];if(!expected || strlen(expected)!=64 || pcm4_identity_digest(path,actual))return -1;return strcmp(actual,expected)?-1:0;}
