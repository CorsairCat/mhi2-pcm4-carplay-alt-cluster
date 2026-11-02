/* Host syscall fault injection for the real readiness publisher. */
#define _POSIX_C_SOURCE 200809L
#include "pcm4_ready.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static int mode,calls;
static const char *target;
static const char *expected;
static size_t published;
static char active_path[1024],shadow[1024];
static const char *stable_path,*stable_text;
int pcm4_test_open(const char *path,int flags,mode_t bits)
{snprintf(active_path,sizeof(active_path),"%s",path);if(mode==6){errno=EACCES;return -1;}return open(path,flags,bits);}
int pcm4_test_unlink(const char *path)
{if(mode==7){errno=EACCES;return -1;}return unlink(path);}
int pcm4_test_close(int fd)
{int rc=close(fd);if(mode==5){errno=EIO;return -1;}return rc;}
ssize_t pcm4_test_write(int fd,const void *data,size_t size)
{
    ssize_t n;int reader;char text[96];
    calls++;
    if(stable_path){
        char prior[96]={0};int held=open(stable_path,O_RDONLY);assert(held>=0);
        assert(read(held,prior,sizeof(prior)-1)==(ssize_t)strlen(stable_text));close(held);
        assert(!strcmp(prior,stable_text));
    }
    if(mode==2 && calls==1){errno=EINTR;return -1;}
    if(mode==3 && calls>1){errno=ENOSPC;return -1;}
    if(mode==4)return 0;
    if(mode==1)size=1;
    if(mode==3)size=3;
    n=write(fd,data,size);
    if(n>0){
        published+=(size_t)n;
        reader=open(active_path,O_RDONLY);assert(reader>=0);
        assert(read(reader,text,sizeof(text))==(ssize_t)published);close(reader);
        assert(!memcmp(text,expected,published));
    }
    return n;
}
static void start(int fault)
{mode=fault;calls=0;published=0;}
static void expect_text(const char *path,const char *expected_text)
{
    char text[96]={0};int fd=open(path,O_RDONLY);assert(fd>=0);
    assert(read(fd,text,sizeof(text)-1)==(ssize_t)strlen(expected_text));close(fd);
    assert(!strcmp(text,expected_text));
}
int main(int argc,char **argv)
{
    struct pcm4_ready ready;int fault,fd;char old[96]={0};
    assert(argc==2);target=argv[1];assert(!pcm4_ready_init(&ready,target));
    snprintf(shadow,sizeof(shadow),"%s.next",target);
    expected="PCM4READY1\n123\n456\n";
    for(fault=0;fault<=2;fault++){
        start(fault);assert(!pcm4_ready_publish(&ready,123,456));expect_text(active_path,expected);
    }
    stable_path=target;stable_text=expected;expected="PCM4READY1\n123\n457\n";
    start(1);assert(!pcm4_ready_publish(&ready,123,457));expect_text(shadow,expected);
    stable_path=NULL;
    fd=open(target,O_RDONLY);assert(fd>=0);
    expected="PCM4READY1\n2\n1\n";
    start(1);assert(!pcm4_ready_publish(&ready,2,1));expect_text(target,expected);
    assert(read(fd,old,sizeof(old)-1)==(ssize_t)strlen("PCM4READY1\n123\n456\n"));close(fd);
    assert(!strcmp(old,"PCM4READY1\n123\n456\n"));
    for(fault=3;fault<=6;fault++){
        start(fault);assert(pcm4_ready_publish(&ready,2,1)==-1);
        assert(errno==(fault==3?ENOSPC:fault==6?EACCES:EIO));
        assert(access(target,F_OK)!=0);
        assert(access(shadow,F_OK)!=0);
    }
    start(0);assert(!pcm4_ready_publish(&ready,2,1));
    start(7);assert(pcm4_ready_publish(&ready,2,1)==-1 && errno==EACCES);
    expect_text(target,expected); /* Cannot promise withdrawal if unlink is denied. */
    start(0);assert(pcm4_ready_publish(&ready,0,1)==-1 && errno==EINVAL);
    assert(access(target,F_OK)!=0);
    assert(!pcm4_ready_publish(&ready,2,1));
    assert(pcm4_ready_publish(&ready,UINT64_MAX,1)==-1 && errno==EINVAL);
    assert(access(target,F_OK)!=0);
    assert(!pcm4_ready_publish(&ready,0,0));
    assert(access(shadow,F_OK)!=0);
    puts("PASS: no old/new mixing; complete prefixes; short writes/EINTR; write/zero/close/open/unlink faults; invalid input withdrawal");
    return 0;
}
