/* Kernel-owned supervisor. Only a child returned by our own spawn may be
 * signalled. Exit 75=busy, 1=budget exhausted, 2=configuration/state error. */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "pcm4_health.h"
extern char **environ;
static volatile sig_atomic_t stopping;
static const char *base="/mnt/app/root/pcm4-projection",*ram="/tmp";
static unsigned port=19824,renderer_port=19820,poll_ms=100,backoff_ms=2000;
static uint64_t now_ms(void)
{struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return(uint64_t)t.tv_sec*1000+(unsigned)t.tv_nsec/1000000;}
static void pause_ms(unsigned ms)
{struct timespec t;t.tv_sec=ms/1000;t.tv_nsec=(long)(ms%1000)*1000000;nanosleep(&t,NULL);}
static int renderer_available(void)
{
    int fd=socket(AF_INET,SOCK_STREAM,0),yes=1,rc;struct sockaddr_in a;
    if(fd<0)return -1;
    setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
    memset(&a,0,sizeof(a));a.sin_family=AF_INET;a.sin_port=htons((unsigned short)renderer_port);a.sin_addr.s_addr=htonl(0x7f000001u);
    rc=bind(fd,(struct sockaddr *)&a,sizeof(a));yes=errno;close(fd);
    return !rc?1:yes==EADDRINUSE?0:-1;
}
static void stop(int s){(void)s;stopping=1;}
static int present(const char *dir,const char *name)
{char p[1024];snprintf(p,sizeof(p),"%s/%s",dir,name);return !access(p,F_OK);}
static int active(pid_t parent)
{return !stopping && (!kill(parent,0)||errno==EPERM) && present(base,"enabled") && present(base,"autostart") && !present(ram,"pcm4-renderer-stop") && !present(ram,"pcm4-cluster-disable");}
static void health(pid_t parent,pid_t child,unsigned attempts,const char *phase,int result)
{
    char path[1024],fields[512];snprintf(path,sizeof(path),"%s/pcm4-supervisor-health.txt",ram);
    snprintf(fields,sizeof(fields),"owner_pid=%ld\nchild_pid=%ld\nattempts=%u\nlimit=3\nphase=%s\nlast_result=%d\n",(long)parent,(long)child,attempts,phase,result);
    pcm4_health_write(path,fields);
}
static int budget(pid_t parent,unsigned *attempts,int save)
{
    char path[1024],line[96],extra;long prior;unsigned count;int fd,n;ssize_t size;
    snprintf(path,sizeof(path),"%s/pcm4-supervisor-budget",ram);
    if(!save){
        fd=open(path,O_RDONLY|O_NONBLOCK);if(fd<0)return errno==ENOENT?0:-1;
        size=read(fd,line,sizeof(line)-1);close(fd);if(size<=0)return -1;line[size]=0;
        if(sscanf(line,"PCM4BUDGET1 %ld %u %c",&prior,&count,&extra)!=2 || prior<=1 || count>3)return -1;
        /* New OEM owner = new lifetime budget, matching prior startup policy.
         * This journal never authorizes signalling or identifies a live PID. */
        if(prior==(long)parent)*attempts=count;
        return 0;
    }
    n=snprintf(line,sizeof(line),"PCM4BUDGET1 %ld %u\n",(long)parent,*attempts);
    fd=open(path,O_WRONLY|O_CREAT|O_TRUNC|O_NONBLOCK,0600);if(fd<0)return -1;
    size=write(fd,line,(size_t)n);close(fd);return size==n?0:-1;
}
int main(int argc,char **argv)
{
    int guard,status=0,result=0,check=argc==2 && !strcmp(argv[1],"--check");
    struct sockaddr_in a;pid_t parent,child=0;unsigned attempts=0;char *end;
    char runtime[1024],parent_text[32],self_text[32],log[1024];long value;uint64_t beat=0;
    posix_spawnattr_t attr;posix_spawn_file_actions_t actions;sigset_t empty,defaults;
#ifdef PCM4_HOST_TEST
    if(getenv("PCM4_TEST_BASE"))base=getenv("PCM4_TEST_BASE");
    if(getenv("PCM4_TEST_RAM"))ram=getenv("PCM4_TEST_RAM");
    if(getenv("PCM4_TEST_GUARD_PORT"))port=(unsigned)atoi(getenv("PCM4_TEST_GUARD_PORT"));
    if(getenv("PCM4_TEST_RENDERER_PORT"))renderer_port=(unsigned)atoi(getenv("PCM4_TEST_RENDERER_PORT"));
    poll_ms=20;backoff_ms=80;
#endif
    if(!check){
        if(argc!=2 || argv[1][0]<'0' || argv[1][0]>'9')return 2;
        errno=0;value=strtol(argv[1],&end,10);if(errno||*end||value<=1||value>INT_MAX)return 2;
        parent=(pid_t)value;
    }else parent=0;
    guard=socket(AF_INET,SOCK_DGRAM,0);if(guard<0)return 2;
    memset(&a,0,sizeof(a));a.sin_family=AF_INET;a.sin_port=htons((unsigned short)port);a.sin_addr.s_addr=htonl(0x7f000001u);
    if(bind(guard,(struct sockaddr *)&a,sizeof(a))){result=errno==EADDRINUSE?75:2;close(guard);return result;}
    if(check){close(guard);return 0;}
    if(fcntl(guard,F_SETFD,FD_CLOEXEC)){close(guard);return 2;}
    if(!active(parent)){close(guard);return 0;}
    snprintf(log,sizeof(log),"%s/pcm4-renderer-supervisor.log",ram);
    if(!freopen(log,"w",stdout)){close(guard);return 2;}
    setvbuf(stdout,NULL,_IONBF,0);dup2(STDOUT_FILENO,STDERR_FILENO);
    signal(SIGTERM,stop);signal(SIGINT,stop);signal(SIGHUP,stop);
    if(budget(parent,&attempts,0)){puts("Invalid attempt journal; refusing to reset budget.");result=2;goto done;}
    snprintf(runtime,sizeof(runtime),"%s/pcm4-projection-runtime",base);
    snprintf(parent_text,sizeof(parent_text),"%ld",(long)parent);
    snprintf(self_text,sizeof(self_text),"%ld",(long)getpid());
    puts("PCM4 automatic renderer supervisor starting.");
    while(active(parent)){
        char *args[]={runtime,"--enable","/armle/lib/libnvss_video.so","--owner-pid",parent_text,"--supervisor-pid",self_text,NULL};
        int rc;uint64_t deadline;
        if(attempts>=3){puts("Attempt limit reached; no further launches for this owner.");result=1;break;}
        /* Let an orphan renderer finish cleanup; never signal the occupant. */
        deadline=now_ms()+20000;rc=0;
        while(active(parent) && !(rc=renderer_available()) && now_ms()<deadline){
            if(now_ms()-beat>=1000){health(parent,0,attempts,"waiting-renderer",0);beat=now_ms();}
            pause_ms(poll_ms);
        }
        if(!active(parent))break;
        if(rc!=1){result=2;puts("Renderer endpoint unavailable; no process signalled.");break;}
        attempts++;if(budget(parent,&attempts,1)){result=2;break;}
        printf("Renderer attempt %u\n",attempts);health(parent,0,attempts,"spawning",0);
        rc=posix_spawnattr_init(&attr);if(rc){result=2;break;}
        rc=posix_spawn_file_actions_init(&actions);if(rc){posix_spawnattr_destroy(&attr);result=2;break;}
        sigemptyset(&empty);sigemptyset(&defaults);
        sigaddset(&defaults,SIGHUP);sigaddset(&defaults,SIGINT);sigaddset(&defaults,SIGTERM);sigaddset(&defaults,SIGPIPE);sigaddset(&defaults,SIGCHLD);
        rc=posix_spawnattr_setsigmask(&attr,&empty);
        if(!rc)rc=posix_spawnattr_setsigdefault(&attr,&defaults);
        if(!rc)rc=posix_spawnattr_setflags(&attr,POSIX_SPAWN_SETSIGMASK|POSIX_SPAWN_SETSIGDEF);
        if(!rc)rc=posix_spawn_file_actions_addopen(&actions,STDOUT_FILENO,"/dev/null",O_WRONLY,0);
        if(!rc)rc=posix_spawn_file_actions_addopen(&actions,STDERR_FILENO,"/dev/null",O_WRONLY,0);
        if(!rc)rc=posix_spawn(&child,runtime,&actions,&attr,args,environ);
        posix_spawn_file_actions_destroy(&actions);posix_spawnattr_destroy(&attr);
        if(rc){child=0;printf("Renderer spawn failed: %d\n",rc);}
        else{
            deadline=0;
            for(;;){
                pid_t waited=waitpid(child,&status,WNOHANG);
                if(waited==child){rc=WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);break;}
                if(waited<0 && errno!=EINTR){rc=2;break;}
                if(!active(parent) && !deadline){kill(child,SIGTERM);deadline=now_ms()+17000;}
                if(deadline && now_ms()>=deadline){kill(child,SIGKILL);while(waitpid(child,&status,0)<0 && errno==EINTR){}rc=137;break;}
                if(now_ms()-beat>=1000){health(parent,child,attempts,deadline?"stopping":"running",0);beat=now_ms();}
                pause_ms(poll_ms);
            }
            child=0;printf("Renderer exited: %d\n",rc);
        }
        health(parent,0,attempts,"between-launches",rc);
        deadline=now_ms()+backoff_ms;
        while(active(parent) && now_ms()<deadline)pause_ms(poll_ms);
    }
done:
    health(parent,0,attempts,result==1?"exhausted":result==2?"state-error":"stopped",result);
    close(guard);return result;
}
