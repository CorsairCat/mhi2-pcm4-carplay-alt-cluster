/* JP only. The 971 volatile level file can turn projection off but cannot
 * enable features or change persistent settings. */
#ifndef PCM4_JP_PAUSE_H
#define PCM4_JP_PAUSE_H
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
static inline int pcm4_jp_paused(const char *path)
{
    struct stat st;
    char b[4];
    if (lstat(path,&st) || !S_ISREG(st.st_mode)) return 0;
    int fd=open(path,O_RDONLY|O_NONBLOCK);
    if(fd<0)return 0;
    ssize_t n=read(fd,b,sizeof(b));
    close(fd);
    return n>0 && b[0]=='0' && (n==1 || (n==2 && b[1]=='\n') ||
            (n==3 && b[1]=='\r' && b[2]=='\n'));
}
#endif
