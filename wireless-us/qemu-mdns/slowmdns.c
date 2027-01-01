/* test-only launcher: exec the shipped responder; a watcher stops it for STALL_MS
 * at the moment its socket appears (emulates a start-up stall), then continues it. */
#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <poll.h>
int main(void){ pid_t me=getpid(); int stall=atoi(getenv("STALL_MS")?getenv("STALL_MS"):"0"); int after=atoi(getenv("STALL_AFTER_MS")?getenv("STALL_AFTER_MS"):"0");
 if(stall>0 && !fork()){ struct stat s; int i; for(i=0;i<8000 && stat("/var/run/mdnsw/mdnsd",&s);i++) poll(0,0,1);
   if(after) poll(0,0,after); kill(me,SIGSTOP); poll(0,0,stall); kill(me,SIGCONT); _exit(0);} 
 execl("/proc/boot/pcm4ac-mdnsd","/proc/boot/pcm4ac-mdnsd","-f",(char*)0); return 127; }
