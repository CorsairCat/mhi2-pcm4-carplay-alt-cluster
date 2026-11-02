#ifndef PCM4_DB_SNAPSHOT_H
#define PCM4_DB_SNAPSHOT_H
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Flat QNX /tmp slots. Retain one complete old slot during replacement. */
static int pcm4_db_number(const char **at,unsigned *value)
{
    const char *p=*at;unsigned v=0,n=0;
    while(*p>='0' && *p<='9') {
        unsigned digit=(unsigned)(*p-'0');
        if(++n>10 || v>(2147483647u-digit)/10u)return 0;
        v=v*10u+digit;p++;
    }
    if(!n || *p!='\n')return 0;
    *at=p+1;*value=v;return 1;
}
static int pcm4_db_slot(const char *path,unsigned *seq,unsigned *profile)
{
    char data[98];const char *p;unsigned checksum;ssize_t n;int fd;
    fd=open(path,O_RDONLY|O_NONBLOCK);if(fd<0)return 0;
    n=read(fd,data,97);close(fd);
    if(n<0 || n>96)return 0;
    data[n]=0;if(n<8 || memcmp(data,"PCM4DB1\n",8))return 0;p=data+8;
    if(!pcm4_db_number(&p,seq) || !*seq || !pcm4_db_number(&p,profile) ||
       !pcm4_db_number(&p,&checksum))return 0;
    if(*profile>=512 || (*profile&3u)==3 || (*profile&12u)==12 || (*profile&48u)==48)return 0;
    return (size_t)(p-data)+5u==(size_t)n && !memcmp(p,"END1\n",5) &&
        (*seq^*profile^1234567u)==checksum;
}
static int pcm4_db_profile(unsigned *profile)
{
    char path[256];const char *prefix="/tmp/pcm4-db-";
    unsigned sa=0,sb=0,a=0,b=0;int va,vb;
#ifdef PCM4_HOST_TEST
    prefix=getenv("PCM4_TEST_DB_PREFIX");if(!prefix)return 0;
#endif
    if(snprintf(path,sizeof(path),"%ssettings-a",prefix)>=(int)sizeof(path))return 0;
    va=pcm4_db_slot(path,&sa,&a);
    if(snprintf(path,sizeof(path),"%ssettings-b",prefix)>=(int)sizeof(path))return 0;
    vb=pcm4_db_slot(path,&sb,&b);
    if(!va && !vb)return 0;
    if(va && vb && sa==sb && a!=b)return 0;
    *profile=va && (!vb || sa>=sb)?a:b;return 1;
}
#endif
