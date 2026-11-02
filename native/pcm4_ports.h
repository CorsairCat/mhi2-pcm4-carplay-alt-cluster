#ifndef PCM4_PORTS_H
#define PCM4_PORTS_H
/* Saved MU1476 carplay0 TCP policy, not a claim about active PF rules. */
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
static const unsigned short pcm4_aux_ports[] = {6000,7001,7100,6200};
static inline int pcm4_port_candidate(unsigned port)
{
    unsigned i;
    for(i=0;i<sizeof(pcm4_aux_ports)/sizeof(pcm4_aux_ports[0]);i++)
        if(port==pcm4_aux_ports[i])return 1;
    return 0;
}
static inline int pcm4_port_allowed(unsigned port)
{
    return port==5000 || port==5001 || port==5010 || port==6000 || port==6001 ||
        port==6030 || port==6100 || port==6200 || port==7000 || port==7001 || port==7100;
}
/* Wildcard bind: REUSEADDR permits reconnect after TIME_WAIT; no REUSEPORT,
 * no connecting to OEM services. bind+listen rejects an active TCP listener.
 * Caller owns the descriptor; keeping it eliminates check-then-bind races.
 * listen_now=0 probes bindability only and does not accept any connections. */
static inline int pcm4_port_bind(int family,unsigned port,int listen_now)
{
    union {struct sockaddr_in v4;struct sockaddr_in6 v6;} address;
    socklen_t size;int fd,off=0,error,one=1;
    if(!pcm4_port_allowed(port)){errno=EACCES;return -1;}
    fd=socket(family,SOCK_STREAM,IPPROTO_TCP);if(fd<0)return -1;
    if(fd>=FD_SETSIZE){errno=EMFILE;goto failed;}
    if(fcntl(fd,F_SETFL,O_NONBLOCK))goto failed;
    if(setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one)))goto failed;
    memset(&address,0,sizeof(address));
    if(family==AF_INET6){
        if(setsockopt(fd,IPPROTO_IPV6,IPV6_V6ONLY,&off,sizeof(off)))goto failed;
        address.v6.sin6_family=AF_INET6;address.v6.sin6_port=htons((unsigned short)port);size=sizeof(address.v6);
    }else if(family==AF_INET){
        address.v4.sin_family=AF_INET;address.v4.sin_port=htons((unsigned short)port);size=sizeof(address.v4);
    }else {errno=EAFNOSUPPORT;goto failed;}
    if(bind(fd,(struct sockaddr *)&address,size))goto failed;
    if(listen_now && listen(fd,1))goto failed;
    return fd;
failed:error=errno;close(fd);errno=error;return -1;
}
#endif
