/* libpcm4-mdns-guard.so (0.8.2): preloaded into the stock wired dio_manager only.
 *
 * Stock dio_manager stops a running mdnsd when a wired CarPlay session starts and
 * again when it ends, even one it did not start. On PCM4 that responder belongs to
 * wireless_runtime, which restarts it; every wired session therefore cost the
 * wireless side its mDNS responder twice, the second time about 10 s before the
 * wireless session after the cable is pulled.
 *
 * This library replaces kill() and skips a TERM or KILL only when all of these hold
 * (the fallback check the MHI2Q runtime uses in wired mode):
 *   - /tmp/carplay_mdns_managed names a live wireless_runtime (line 1);
 *   - the target's parent is that runtime;
 *   - the target runs /mnt/app/armle/usr/sbin/mdnsd.
 * Every other kill() is passed through unchanged. A crashed runtime (dead pid in the
 * marker) restores the stock behaviour. Each skipped stop is logged once per pid in
 * /tmp/carplay_wrapper.log. Nothing else in the wired dio_manager is touched.
 *
 * GPL-3.0-only. */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#ifdef __QNXNTO__
#include <devctl.h>
#include <sys/procfs.h>
#endif

#define GUARD_MARKER "/tmp/carplay_mdns_managed"
#define GUARD_MDNSD "/mnt/app/armle/usr/sbin/mdnsd"
#define GUARD_LOG "/tmp/carplay_wrapper.log"

typedef int (*kill_fn)(pid_t, int);

#ifndef GUARD_TEST
static
#endif
pid_t guard_marker_owner(const char *text)
{
    char *end = NULL;
    long owner;
    errno = 0;
    owner = strtol(text, &end, 10);
    if (errno || end == text || owner <= 1) return 0;
    if (*end != '\0' && *end != '\n' && *end != '\r' && *end != ' ' && *end != '\t') return 0;
    return (pid_t)owner;
}

#ifndef GUARD_TEST
static
#endif
int guard_path_is_mdnsd(const char *path)
{
    /* procfs may give the mapped path with or without its leading slash. */
    return !strcmp(path, GUARD_MDNSD) || !strcmp(path, GUARD_MDNSD + 1);
}

#ifdef __QNXNTO__
static int responder_of(pid_t pid, pid_t owner)
{
    char path[64];
    int fd;
    procfs_info info;
    union { procfs_debuginfo info; char bytes[sizeof(procfs_debuginfo) + 1024]; } debug;
    int ok;

    snprintf(path, sizeof(path), "/proc/%ld/as", (long)pid);
    fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    memset(&info, 0, sizeof(info));
    memset(&debug, 0, sizeof(debug));
    ok = devctl(fd, DCMD_PROC_INFO, &info, sizeof(info), NULL) == EOK &&
         info.parent == owner &&
         devctl(fd, DCMD_PROC_MAPDEBUG_BASE, &debug, sizeof(debug), NULL) == EOK;
    close(fd);
    debug.bytes[sizeof(debug.bytes) - 1] = 0;
    return ok && guard_path_is_mdnsd(debug.info.path);
}
#else
static int responder_of(pid_t pid, pid_t owner) { (void)pid; (void)owner; return 0; }
#endif

static int managed_responder(pid_t pid, int signo, kill_fn real)
{
    char text[32];
    ssize_t n;
    int fd;
    pid_t owner;

    if (pid <= 1 || (signo != SIGTERM && signo != SIGKILL) || !real) return 0;
    fd = open(GUARD_MARKER, O_RDONLY);
    if (fd < 0) return 0;
    n = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (n <= 0) return 0;
    text[n] = 0;
    owner = guard_marker_owner(text);
    if (owner <= 1 || owner == pid || real(owner, 0) != 0) return 0;
    return responder_of(pid, owner);
}

static void note(pid_t pid, int signo)
{
    static pid_t last;
    char line[128];
    int fd, length;
    if (pid == last) return;
    last = pid;
    length = snprintf(line, sizeof(line),
                      "[mdns-guard] wired dio_manager stop (sig %d) of wireless mDNS responder pid=%ld skipped\n",
                      signo, (long)pid);
    if (length <= 0 || (size_t)length >= sizeof(line)) return;
    fd = open(GUARD_LOG, O_WRONLY | O_APPEND | O_CREAT, 0644);
    if (fd < 0) return;
    (void)write(fd, line, (size_t)length);
    close(fd);
}

#ifndef GUARD_TEST
__attribute__((visibility("default"))) int kill(pid_t pid, int signo)
{
    static kill_fn real;
    int saved = errno;
    if (!real) real = (kill_fn)dlsym(RTLD_NEXT, "kill");
    if (managed_responder(pid, signo, real)) {
        note(pid, signo);
        errno = saved;
        return 0;
    }
    errno = saved;
    return real ? real(pid, signo) : -1;
}
#endif
