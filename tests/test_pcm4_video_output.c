#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

static unsigned send_calls,combined_calls,nodelay_calls;
static ssize_t short_sendmsg(int fd,const struct msghdr *message,int flags)
{
    struct msghdr shortened=*message;struct iovec parts[2];size_t left,i;
    ++send_calls;
    if(message->msg_iovlen==2)++combined_calls;
    if(send_calls==1){errno=EINTR;return -1;}
    if(send_calls==2){errno=EAGAIN;return -1;}
    /* Short writes inside the header, exactly at its end, and inside body. */
    left=send_calls==3?3:send_calls==4?5:send_calls==5?2:65536;
    assert(message->msg_iovlen<=2);
    for(i=0;i<(size_t)message->msg_iovlen && left;i++){
        parts[i]=message->msg_iov[i];
        if(parts[i].iov_len>left)parts[i].iov_len=left;
        left-=parts[i].iov_len;
    }
    shortened.msg_iov=parts;shortened.msg_iovlen=i;
    return sendmsg(fd,&shortened,flags);
}
static int check_setsockopt(int fd,int level,int option,const void *value,socklen_t size)
{
    int result=setsockopt(fd,level,option,value,size);
    if(level==IPPROTO_TCP && option==TCP_NODELAY){
        int enabled=0;socklen_t length=sizeof(enabled);
        assert(!result && !getsockopt(fd,level,option,&enabled,&length) && enabled);
        ++nodelay_calls;
    }
    return result;
}
static int check_sleep(const struct timespec *duration,struct timespec *remaining)
{
    /* Idle/reconnect waits are allowed; successful sends have no 1ms sleep. */
    assert(duration->tv_sec || duration->tv_nsec>=5000000);
    return nanosleep(duration,remaining);
}
#define sendmsg short_sendmsg
#define setsockopt check_setsockopt
#define nanosleep check_sleep
#include "../native/pcm4_video_output.c"
#undef sendmsg
#undef setsockopt
#undef nanosleep

static void keyframe(void){}
static void read_all(int fd,unsigned char *data,size_t size)
{
    while(size){
        fd_set reads;struct timeval timeout={3,0};ssize_t n;
        FD_ZERO(&reads);FD_SET(fd,&reads);
        assert(select(fd+1,&reads,NULL,NULL,&timeout)==1);
        n=recv(fd,data,size,0);assert(n>0);data+=n;size-=(size_t)n;
    }
}
int main(void)
{
    static const unsigned char config[]={1,66,0,30,255,225,0,2,0x67,0,1,0,2,0x68,0};
    static const unsigned char prefix[]={0,0,0,1,0x67,0,0,0,0,1,0x68,0};
    struct sockaddr_in address;int server,peer,yes=1;unsigned frame;
    size_t n=70000;unsigned char *au=malloc(n+4),*received=malloc(n+16);
    assert(au && received);memset(au,0xaa,n+4);au[0]=0;au[1]=1;au[2]=0x11;au[3]=0x70;au[4]=0x65;
    server=socket(AF_INET,SOCK_STREAM,0);assert(server>=0);
    assert(!setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes)));
    memset(&address,0,sizeof(address));address.sin_family=AF_INET;
    address.sin_addr.s_addr=htonl(0x7f000001u);address.sin_port=htons(PCM4_CFG_PORT);
    assert(!bind(server,(struct sockaddr *)&address,sizeof(address)) && !listen(server,1));
    assert(!pcm4_video_begin(1,keyframe));
    {fd_set reads;struct timeval timeout={3,0};FD_ZERO(&reads);FD_SET(server,&reads);
     assert(select(server+1,&reads,NULL,NULL,&timeout)==1);}
    peer=accept(server,NULL,NULL);assert(peer>=0);
    assert(pcm4_video_config(config,sizeof(config))==ALT111_OK);
    for(frame=0;frame<2;frame++){
        unsigned char header[8];size_t size;
        assert(pcm4_video_submit(au,n+4)==ALT111_OK);
        read_all(peer,header,8);assert(!memcmp(header,"P4AU",4));
        size=(size_t)header[4]|(size_t)header[5]<<8|(size_t)header[6]<<16|(size_t)header[7]<<24;
        assert(size==n+4+(frame?0:sizeof(prefix)));read_all(peer,received,size);
        if(!frame)assert(!memcmp(received,prefix,sizeof(prefix)));
        assert(!memcmp(received+(frame?0:sizeof(prefix)),"\0\0\0\1",4));
        assert(!memcmp(received+(frame?0:sizeof(prefix))+4,au+4,n));
    }
    pcm4_video_end();close(peer);close(server);
    assert(nodelay_calls==1 && combined_calls>=4 && send_calls>=8);
    free(au);free(received);
    puts("PASS: combined header/body, TCP_NODELAY, interrupted/blocked sends, partial header/body and multi-chunk frames");
    return 0;
}
