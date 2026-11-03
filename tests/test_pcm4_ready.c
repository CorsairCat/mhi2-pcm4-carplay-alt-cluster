/* Exercise the real writer with injected short writes and I/O failures. */
#define _POSIX_C_SOURCE 200809L
#include "pcm4_ready.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
static int mode,calls;
int pcm4_test_open(const char *p,int f,mode_t bits)
{if(mode==6){errno=EACCES;return -1;}return open(p,f,bits);}
int pcm4_test_unlink(const char *p)
{if(mode==7){errno=EACCES;return -1;}return unlink(p);}
int pcm4_test_close(int fd)
{int rc=close(fd);if(mode==5){errno=EIO;return -1;}return rc;}
ssize_t pcm4_test_write(int fd,const void *p,size_t n)
{
    calls++;
    if(mode==2 && calls==1){errno=EINTR;return -1;}
    if(mode==3 && calls>1){errno=ENOSPC;return -1;}
    if(mode==4)return 0;
    if(mode==1)n=1;
    if(mode==3)n=3;
    return write(fd,p,n);
}
static void record(const char *path)
{
    char text[96]={0},tail;long pid;unsigned long long stamp;struct timespec now;
    int fd=open(path,O_RDONLY);assert(fd>=0);
    assert(read(fd,text,sizeof(text)-1)>0);assert(!close(fd));
    assert(sscanf(text,"PCM4READY2\n%ld\n%llu\nEND1\n%c",&pid,&stamp,&tail)==2);
    assert(pid==(long)getpid());assert(!clock_gettime(CLOCK_REALTIME,&now));
    assert(stamp<=(unsigned long long)now.tv_sec*1000+now.tv_nsec/1000000);
    assert(stamp+3000>(unsigned long long)now.tv_sec*1000+now.tv_nsec/1000000);
}
int main(int argc,char **argv)
{
    struct pcm4_ready r;struct stat before,after;int fault;
    assert(argc==2 && !pcm4_ready_init(&r,argv[1]));
    for(fault=0;fault<=2;fault++){
        mode=fault;calls=0;assert(!pcm4_ready_publish(&r,1,1));record(argv[1]);
    }
    assert(!stat(argv[1],&before));
    for(fault=0;fault<100;fault++){assert(!pcm4_ready_publish(&r,1,2));}
    assert(!stat(argv[1],&after) && before.st_ino==after.st_ino);
    for(fault=3;fault<=6;fault++){
        mode=fault;calls=0;assert(!pcm4_ready_publish(&r,1,3));
        assert(access(argv[1],F_OK)==0); /* I/O failure does not destroy ownership or stop decoder. */
        mode=0;assert(!pcm4_ready_publish(&r,1,4));record(argv[1]);
    }
    mode=7;assert(pcm4_ready_publish(&r,0,0)==-1);
    mode=0;assert(pcm4_ready_publish(&r,UINT64_MAX,1)==-1);
    assert(access(argv[1],F_OK)!=0);
    assert(!pcm4_ready_publish(&r,1,1));
    assert(!pcm4_ready_publish(&r,0,0) && access(argv[1],F_OK)!=0);
    puts("PASS: stable inode; PID/wall timestamp; short writes/EINTR; nonfatal open/write/close failures and retry; withdrawal");
    return 0;
}
