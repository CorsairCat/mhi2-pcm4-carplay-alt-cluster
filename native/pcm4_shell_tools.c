#define _POSIX_C_SOURCE 200809L
/* Minimal original helpers for commands absent from normal PCM4 MU1476. */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "pcm4_ports.h"

static int ports(int require_free,int quick)
{
    static const unsigned short inspect[]={5000,5001,5010,6000,6001,6030,6100,6200,7000,7001,7100,6031,65502};
    unsigned i;int family,fd,error,available=0,v6error=0;
    puts("Saved MU1476 policy only; a local listen probe does not prove phone reachability or identify an owner.");
    for(i=0;i<sizeof(inspect)/sizeof(inspect[0]);i++){
        if(quick && !pcm4_port_candidate(inspect[i]))continue;
        if(!pcm4_port_allowed(inspect[i])){printf("TCP %u POLICY-NOT-ALLOWED (not probed)\n",inspect[i]);continue;}
        for(family=0;family<2;family++){
            fd=pcm4_port_bind(family?AF_INET:AF_INET6,inspect[i],1);error=errno;
            if(fd>=0){close(fd);printf("TCP %u %s AVAILABLE-AT-PROBE\n",inspect[i],family?"IPv4":"IPv6-dualstack");
                if(pcm4_port_candidate(inspect[i]) &&
                   (!family || v6error==EAFNOSUPPORT || v6error==EPROTONOSUPPORT ||
                    v6error==ENOPROTOOPT || v6error==EINVAL))available=1;
                if(!family)v6error=0;
            }else {
                if(!family)v6error=error;
                printf("TCP %u %s %s errno=%d (%s)\n",inspect[i],family?"IPv4":"IPv6-dualstack",
                    error==EADDRINUSE?"IN-USE":"CHECK-ERROR",error,strerror(error));
            }
        }
    }
    puts("Brief listen probes closed without accept; receiver rechecks at SETUP. No services contacted or stopped.");
    return require_free && !available?2:0;
}

int main(int argc, char **argv)
{
    if(argc==2 && !strcmp(argv[1],"monotonic-ms")) {
        struct timespec t;
        if(clock_gettime(CLOCK_MONOTONIC,&t))return 2;
        printf("%llu\n",(unsigned long long)t.tv_sec*1000+(unsigned long long)t.tv_nsec/1000000);
        return 0;
    }
    if(argc==2 && !strcmp(argv[1],"ports"))return ports(0,0);
    if(argc==2 && !strcmp(argv[1],"ports-require-free"))return ports(1,0);
    if(argc==2 && !strcmp(argv[1],"ports-quick"))return ports(0,1);
    if(argc==2 && !strcmp(argv[1],"ports-quick-require-free"))return ports(1,1);
    if (argc == 2 && strcmp(argv[1], "stamp") == 0) {
        time_t now = time(NULL);
        struct tm *value = gmtime(&now);
        char text[32];
        if (now == (time_t)-1 || !value || !strftime(text, sizeof(text), "%Y%m%d-%H%M%S", value)) {
            fprintf(stderr, "Cannot obtain UTC timestamp\n");
            return 2;
        }
        puts(text);
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "rmdir") == 0) {
        if (rmdir(argv[2]) == 0) return 0;
        fprintf(stderr, "rmdir %s: errno=%d (%s)\n", argv[2], errno, strerror(errno));
        return 2;
    }
    fprintf(stderr, "usage: pcm4tools.exe stamp | monotonic-ms | rmdir EMPTY_DIRECTORY | ports | ports-require-free | ports-quick | ports-quick-require-free\n");
    return 2;
}
