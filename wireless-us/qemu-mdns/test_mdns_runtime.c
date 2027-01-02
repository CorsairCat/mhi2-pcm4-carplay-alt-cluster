/* 0.8.4 wireless_runtime / mdns_probe regression on QNX 6.5 (QEMU), with the
 * shipped pcm4ac-mdnsd. slowmdns stops the responder for STALL_MS at socket+AFTER. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <poll.h>
static const char *SOCK="/var/run/mdnsw/mdnsd", *PIDF="/var/run/mdnsw/mdnsd.pid";
static long now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000L+t.tv_nsec/1000000;}
static void ms(int n){poll(0,0,n);}
static int fails;
static void check(const char*what,int ok){printf("  %s: %s\n",ok?"ok":"FAIL",what);if(!ok)fails++;}
static int clean_files(void){struct stat s;return stat(SOCK,&s)&&stat(PIDF,&s);}
static int pidfile(void){char b[32]="";FILE*f=fopen(PIDF,"r");if(f){if(!fgets(b,sizeof b,f))b[0]=0;fclose(f);}return atoi(b);}
static void show(const char*tag){struct stat s;int a=stat(SOCK,&s),b=stat(PIDF,&s);int p=pidfile();
 printf("  [%s] socket:%s pidfile:%s pid=%d alive=%d\n",tag,a?"absent":"EXISTS",b?"absent":"EXISTS",p,p>1?kill(p,0)==0:-1);}
static void clean(void){int p=pidfile();if(p>1){kill(p,SIGCONT);kill(p,SIGKILL);}ms(100);unlink(SOCK);unlink(PIDF);}
static int probe(void){pid_t p=fork();if(!p){execl("/proc/boot/mdns_probe","mdns_probe",(char*)0);_exit(127);}int st;long t=now();waitpid(p,&st,0);int r=WIFEXITED(st)?WEXITSTATUS(st):-1;printf("  probe=%d in %ld ms\n",r,now()-t);return r;}
static pid_t start_responder(void){pid_t d=fork();if(!d){execl("/proc/boot/pcm4ac-mdnsd","pcm4ac-mdnsd","-f",(char*)0);_exit(127);}struct stat s;long t=now();while(stat(SOCK,&s)&&now()-t<8000)ms(5);ms(300);return d;}
static int runtime_once(void){long t0=now();pid_t p=fork();if(!p){dup2(1,2);execl("/proc/boot/wireless_runtime","wireless_runtime","/proc/boot/test_mdns_runtime",(char*)0);_exit(127);}int st;waitpid(p,&st,0);printf("  (runtime returned %d after %ld ms)\n",WIFEXITED(st)?WEXITSTATUS(st):-1,now()-t0);return WIFEXITED(st)?WEXITSTATUS(st):-1;}
static void env(const char*bin,const char*stall,const char*after,const char*dummy){setenv("CP_MDNS_BINARY",bin,1);setenv("STALL_MS",stall,1);setenv("STALL_AFTER_MS",after,1);setenv("DUMMY_MS",dummy,1);}
#define SLOW "/proc/boot/slowmdns"
#define REAL "/proc/boot/pcm4ac-mdnsd"
int main(int c,char**v){ setvbuf(stdout,0,_IONBF,0);
 if(c==1){ const char*e=getenv("DUMMY_MS"); const char*h=getenv("HANG_AFTER_MS");
   if(h&&atoi(h)>0){ms(atoi(h));int p=pidfile();printf("  (test: SIGSTOP responder pid=%d)\n",p);if(p>1)kill(p,SIGSTOP);}
   ms(e?atoi(e):2000); return 0; }
 mkdir("/var/run/mdnsw",0755);
 setenv("H","/proc/boot",1);setenv("CP_SI_CONTROL","/tmp/si.sock",1);setenv("CP_MDNS_LOCK","/var/run/rt.lock",1);setenv("CP_MDNS_MARKER","/dev/shmem/marker",1);
 setenv("CP_MDNS_RUN_DIR","/var/run/mdnsw",1);setenv("DNSSD_UDS_PATH",SOCK,1);
 printf("--- A control: no stall\n");clean();env(SLOW,"0","0","1500");check("A ready, files removed",runtime_once()==0&&clean_files());
 printf("--- B boot 2: stall 1500 ms at the moment the socket appears\n");clean();env(SLOW,"1500","0","1500");check("B ready, files removed",runtime_once()==0&&clean_files());
 printf("--- C stall 5000 ms at socket+0\n");clean();env(SLOW,"5000","0","1500");check("C ready, files removed",runtime_once()==0&&clean_files());
 printf("--- D stall 12000 ms at socket+0 (past the 8 s deadline), then a normal start\n");clean();env(SLOW,"12000","0","1500");check("D1 gives up, files removed",runtime_once()==1&&clean_files());ms(5000);env(SLOW,"0","0","1500");check("D2 next start ready",runtime_once()==0&&clean_files());
 printf("--- E stale socket + pid file of a SIGKILLed responder\n");clean();{pid_t d=start_responder();kill(d,SIGKILL);waitpid(d,0,0);}show("before");check("E probe says 3 (nobody accepts)",probe()==3);env(SLOW,"0","0","1500");check("E stale endpoint cleared, ready",runtime_once()==0&&clean_files());
 printf("--- F1 hung responder (SIGSTOP) that an earlier runtime started (runtime-child names it)\n");clean();{pid_t m=fork();if(!m){pid_t d=start_responder();kill(d,SIGSTOP);FILE*f=fopen("/var/run/mdnsw/runtime-child","w");fprintf(f,"%d\n",d);fclose(f);_exit(0);}waitpid(m,0,0);int d=pidfile();show("before (orphaned)");env(REAL,"0","0","1500");check("F1 replaced, ready",runtime_once()==0&&clean_files());check("F1 old responder stopped, record gone",kill(d,0)!=0&&access("/var/run/mdnsw/runtime-child",F_OK)!=0);}
 printf("--- F2 hung responder this runtime never started: left alone\n");clean();unlink("/var/run/mdnsw/runtime-child");{pid_t d=start_responder();kill(d,SIGSTOP);show("before");env(REAL,"0","0","1500");check("F2 left alone",runtime_once()==1&&kill(d,0)==0);kill(d,SIGKILL);waitpid(d,0,0);}
 printf("--- G endpoint pid names another live program\n");clean();{pid_t z=fork();if(!z){ms(30000);_exit(0);}pid_t d=start_responder();kill(d,SIGKILL);waitpid(d,0,0);FILE*f=fopen(PIDF,"w");fprintf(f,"%d\n",z);fclose(f);show("before");env(REAL,"0","0","1500");check("G left alone",runtime_once()==1&&kill(z,0)==0);kill(z,SIGKILL);waitpid(z,0,0);}
 printf("--- H responder hangs 3 s after start; health probes restore it, bootstrap kept\n");clean();setenv("HANG_AFTER_MS","3000",1);setenv("CP_MDNS_HEALTH_MS","2000",1);env(REAL,"0","0","20000");check("H restored, bootstrap kept, clean exit",runtime_once()==0&&clean_files());unsetenv("HANG_AFTER_MS");
 clean(); printf("=== done fails=%d\n",fails); return fails!=0; }
