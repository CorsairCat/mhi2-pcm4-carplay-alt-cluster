/* Host-only spawn boundary test; never starts PCM binaries. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <time.h>
static int spawn_error,spawn_calls,wait_calls,mode,pauses;
static int fake_spawn(pid_t *pid,const char *path,const posix_spawn_file_actions_t *actions,
                      const posix_spawnattr_t *attr,char *const args[],char *const env[])
{
    sigset_t mask,defaults;short flags;char parent[32];
    spawn_calls++;
    assert(!strcmp(path,"/bin/sh") && !actions);
    assert(!strcmp(args[1],"/mnt/app/root/pcm4-projection/supervisor.sh"));
    snprintf(parent,sizeof(parent),"%ld",(long)getpid());
    assert(!strcmp(args[2],parent) && !args[3]);
    assert(env[0] && !strncmp(env[0],"PATH=",5) && !env[1]);
    assert(!posix_spawnattr_getflags(attr,&flags));
    assert((flags & (POSIX_SPAWN_SETSIGMASK|POSIX_SPAWN_SETSIGDEF)) == (POSIX_SPAWN_SETSIGMASK|POSIX_SPAWN_SETSIGDEF));
    assert(!posix_spawnattr_getsigmask(attr,&mask) && !sigismember(&mask,SIGTERM));
    assert(!posix_spawnattr_getsigdefault(attr,&defaults) && sigismember(&defaults,SIGTERM));
    *pid=12345;return spawn_error;
}
static pid_t fake_waitpid(pid_t child,int *status,int options)
{
    assert(child==12345 && !options);wait_calls++;
    if(wait_calls==1){errno=EINTR;return -1;}
    *status=mode==1 && spawn_calls<3?75<<8:mode==2?75<<8:mode==3?SIGKILL:mode==4?1<<8:mode==5?2<<8:0;return child;
}
#define posix_spawn fake_spawn
#define waitpid fake_waitpid
#include "../native/pcm4_autostart.c"
int main(void)
{
    launch(NULL);assert(spawn_calls==1 && wait_calls==2);
    spawn_error=EAGAIN;launch(NULL);assert(spawn_calls==2 && wait_calls==2);
    spawn_error=0;
    for(mode=1;mode<=5;mode++){
        spawn_calls=wait_calls=pauses=0;launch(NULL);
        assert(spawn_calls==1 && pauses==0);
    }
    puts("PASS: one shell launch per request, no supervisor replacement or budget reset");
    puts("PASS: spawn environment, parent identity, signal reset, EINTR reaping and failure handling");
    return 0;
}
