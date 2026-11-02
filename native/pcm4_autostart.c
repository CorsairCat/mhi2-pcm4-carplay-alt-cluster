#define _POSIX_C_SOURCE 200809L
#include "pcm4_autostart.h"
#include <errno.h>
#include <pthread.h>
#include <spawn.h>
#include <signal.h>
#include <stdio.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include "pcm4_trace.h"
static void *launch(void *unused)
{
    pid_t child;int rc,status;char parent[32];posix_spawnattr_t attr;sigset_t mask,defaults;
    char *args[]={"/bin/sh","/mnt/app/root/pcm4-projection/supervisor.sh",parent,NULL};
    char *env[]={"PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin",NULL};
    (void)unused;
    snprintf(parent,sizeof(parent),"%ld",(long)getpid());
    rc=posix_spawnattr_init(&attr);if(rc){pcm4_trace("autostart-attributes-failed",rc,0);return NULL;}
    sigemptyset(&mask);sigemptyset(&defaults);
    sigaddset(&defaults,SIGHUP);sigaddset(&defaults,SIGINT);sigaddset(&defaults,SIGTERM);
    sigaddset(&defaults,SIGCHLD);sigaddset(&defaults,SIGPIPE);
    rc=posix_spawnattr_setsigmask(&attr,&mask);
    if(!rc)rc=posix_spawnattr_setsigdefault(&attr,&defaults);
    if(!rc)rc=posix_spawnattr_setflags(&attr,POSIX_SPAWN_SETSIGMASK|POSIX_SPAWN_SETSIGDEF);
    if(!rc)rc=posix_spawn(&child,"/bin/sh",NULL,&attr,args,env);
    posix_spawnattr_destroy(&attr);
    if(rc){pcm4_trace("autostart-spawn-failed",rc,0);return NULL;}
    pcm4_trace("autostart-spawned",child,0);
    while(waitpid(child,&status,0)<0){if(errno!=EINTR){pcm4_trace("autostart-wait-failed",errno,child);return NULL;}}
    pcm4_trace("autostart-exited",WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status),child);
    return NULL;
}
int pcm4_autostart_request(void)
{
    pthread_attr_t attr;pthread_t thread;int rc;
    rc=pthread_attr_init(&attr);if(rc)return rc;
    rc=pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
    if(!rc)rc=pthread_create(&thread,&attr,launch,NULL);
    pthread_attr_destroy(&attr);return rc;
}
