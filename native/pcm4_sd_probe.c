/* Standalone SD diagnostic: no graphics, hooks, mount changes or overwrites. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <unistd.h>

static int probe(const char *directory, int long_name)
{
    char path[1024];
    const char payload[] = "PCM4 SD probe\n";
    int fd, saved, failed = 0;
    if (snprintf(path, sizeof(path), long_name ? "%s/pcm4-write-probe-%lu.txt" : "%s/p%06lx.tmp",
                 directory, (unsigned long)getpid() & 0xffffffUL) >= (int)sizeof(path)) return 1;
    printf("CREATE %s\n", path);
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) {
        saved = errno;
        printf("FAIL open: errno=%d (%s)\n", saved, strerror(saved));
        return 1;
    }
    if (write(fd, payload, sizeof(payload)-1) != (ssize_t)(sizeof(payload)-1)) {
        saved = errno;
        printf("FAIL write: errno=%d (%s)\n", saved, strerror(saved));
        failed = 1;
    }
    if (fsync(fd) < 0) {
        saved = errno;
        printf("FAIL fsync: errno=%d (%s)\n", saved, strerror(saved));
        failed = 1;
    }
    if (close(fd) < 0) {
        saved = errno;
        printf("FAIL close: errno=%d (%s)\n", saved, strerror(saved));
        failed = 1;
    }
    if (unlink(path) < 0) {
        saved = errno;
        printf("FAIL cleanup: errno=%d (%s); retained %s\n", saved, strerror(saved), path);
        return 1;
    }
    if (!failed) printf("PASS create/write/flush/remove\n");
    return failed;
}

static int directory(const char *path)
{
    struct stat st;
    struct statvfs fs;
    int saved, failed = 0;
    printf("DIRECTORY %s\n", path);
    if (stat(path, &st) < 0) {
        saved = errno;
        printf("FAIL stat: errno=%d (%s)\n", saved, strerror(saved));
        return 1;
    }
    printf("mode=%lo uid=%lu gid=%lu\n", (unsigned long)(st.st_mode & 07777),
           (unsigned long)st.st_uid, (unsigned long)st.st_gid);
    if (statvfs(path, &fs) == 0)
        printf("filesystem flags=0x%lx read_only=%s free_blocks=%lu\n",
               (unsigned long)fs.f_flag, (fs.f_flag & ST_RDONLY) ? "yes" : "no",
               (unsigned long)fs.f_bavail);
    else {
        saved = errno;
        printf("statvfs errno=%d (%s)\n", saved, strerror(saved));
    }
    failed |= probe(path, 0);
    failed |= probe(path, 1);
    return failed;
}

int main(int argc, char **argv)
{
    struct utsname node;
    char project[1024];
    int failed;
    if (argc != 2) { fprintf(stderr, "usage: sdprobe.exe SD_ROOT\n"); return 2; }
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("PCM4 SD CHECK r7-menu3; no hooks/graphics/application changes\n");
    printf("uid=%lu euid=%lu gid=%lu\n", (unsigned long)getuid(),
           (unsigned long)geteuid(), (unsigned long)getgid());
    if (uname(&node) == 0) printf("node=%s system=%s\n", node.nodename, node.sysname);
    if (snprintf(project, sizeof(project), "%s/pcm4-tests", argv[1]) >= (int)sizeof(project)) return 2;
    failed = directory(argv[1]);
    failed |= directory(project);
    printf("SD CHECK %s; photograph complete output if any FAIL\n", failed ? "FAIL" : "PASS");
    return failed ? 2 : 0;
}
