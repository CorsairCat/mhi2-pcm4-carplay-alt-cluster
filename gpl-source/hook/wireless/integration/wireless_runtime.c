/* Own mDNS lifetime around the existing DIO generation supervisor.
 * All waits are bounded. A responder discovered through IPC is never killed.
 * No PID file is treated as authority; only unreaped direct children are signalled.
 *
 * 0.8.4 (pcm4ac): with its own run directory (CP_MDNS_RUN_DIR, the wireless
 * responder pcm4ac-mdnsd in /var/run/mdnsw) the endpoint belongs to this
 * runtime alone, and three rules change:
 * - a slow start-up probe is "not ready yet", never fatal: the responder gets
 *   the whole ready deadline (MU1101 0.8.4-rc2 boot 2: one probe over 1 s
 *   stopped a responder that had not yet hooked SIGTERM, it died by the
 *   default action and its socket stayed; every later probe hung);
 * - a socket or pid file left by a dead responder is removed (after any stop,
 *   and before a start); a live process named in the pid file that does not
 *   answer is stopped first only if this runtime started it (its pid is also
 *   in the runtime's own record, runtime-child; QNX 6.5 has no reliable
 *   process name for it); any other live process is left alone;
 * - in SI mode a lost responder is restarted with the bootstrap kept, after
 *   two failed health probes in a row.
 * Log lines carry the uptime in seconds.
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stopping;
static void stop_signal(int n) { (void)n; stopping = 1; }
static uint64_t now_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}
static void say(const char *format, ...)
{
    char line[320]; va_list args; uint64_t t = now_ms();
    int n = snprintf(line, sizeof(line), "[%5llu.%03llu] [wireless-runtime] ",
                     (unsigned long long)(t / 1000), (unsigned long long)(t % 1000));
    if (n < 0 || n >= (int)sizeof(line) - 2) return;
    va_start(args, format);
    int m = vsnprintf(line + n, sizeof(line) - (size_t)n - 1, format, args);
    va_end(args);
    if (m < 0) return;
    n += m < (int)sizeof(line) - n - 1 ? m : (int)sizeof(line) - n - 2;
    line[n++] = '\n'; line[n] = 0;
    (void)fputs(line, stderr);
}
static const char *value(const char *key, const char *fallback)
{
    const char *s = getenv(key);
    return s && *s ? s : fallback;
}
/* Prefer QNX4 in-RAM /ramdisk/var/run (supports fcntl F_SETLK/F_GETLK without
 * holding open O_RDWR descriptors on flash /mnt/persist during shutdown). */
static const char *default_lock_path(const char *key, const char *ramdisk_path, const char *persist_path)
{
    const char *s = getenv(key);
    if (s && *s) return s;
    return access("/ramdisk/var/run", W_OK) == 0 ? ramdisk_path : persist_path;
}
static int number(const char *key, int fallback, int minimum, int maximum)
{
    const char *s = getenv(key); char *end;
    if (!s || !*s) return fallback;
    long n = strtol(s, &end, 10);
    return *end || n < minimum || n > maximum ? fallback : (int)n;
}
static int reaped(pid_t *pid, int *status)
{
    if (*pid <= 0) return 1;
    pid_t got = waitpid(*pid, status, WNOHANG);
    if (got == *pid) { *pid = -1; return 1; }
    if (got < 0 && errno == ECHILD) { *status = -1; *pid = -1; return 1; }
    return 0;
}
static int wait_child(pid_t *pid, int milliseconds, int *status)
{
    uint64_t end = now_ms() + (unsigned)milliseconds;
    do {
        if (reaped(pid, status)) return 0;
        (void)poll(NULL, 0, 20);
    } while (now_ms() && now_ms() < end);
    return -1;
}
static int stop_child(pid_t *pid, int grace, int force, int *status)
{
    if (reaped(pid, status)) return 0;
    (void)kill(*pid, SIGTERM);
    if (!wait_child(pid, grace, status)) return 0;
    if (!force) return -1;
    (void)kill(*pid, SIGKILL);
    return wait_child(pid, 500, status);
}
static void say_exit(const char *what, long pid, int status)
{
    if (status == -1) say("%s=%ld gone (not reaped here)", what, pid);
    else if (WIFSIGNALED(status)) say("%s=%ld killed by signal %d", what, pid, WTERMSIG(status));
    else if (WIFEXITED(status)) say("%s=%ld exited %d", what, pid, WEXITSTATUS(status));
}
static pid_t launch(const char *path, int responder)
{
    pid_t pid = fork();
    if (!pid) {
        struct sigaction action;
        memset(&action, 0, sizeof(action)); action.sa_handler = SIG_DFL;
        sigemptyset(&action.sa_mask);
        sigaction(SIGTERM, &action, NULL); sigaction(SIGINT, &action, NULL);
        sigaction(SIGHUP, &action, NULL);
        if (responder) {
            const char *preload = getenv("CP_MDNS_PRELOAD");
            if (preload && *preload) setenv("LD_PRELOAD", preload, 1);
            else unsetenv("LD_PRELOAD");
            execl(path, path, "-f", (char *)NULL);
        } else {
            unsetenv("LD_PRELOAD");
            execl(path, path, (char *)NULL);
        }
        _exit(127);
    }
    return pid;
}
static int probe(const char *path, int timeout)
{
    pid_t pid = launch(path, 0);
    if (pid < 0) return 1;
    int status = 0;
    if (wait_child(&pid, timeout, &status)) {
        (void)stop_child(&pid, 100, 1, &status);
        return 124;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
static int runtime_lock(const char *path)
{
    int fd = open(path, O_RDWR | O_CREAT, 0600);
    struct stat st; struct flock lock;
    if (fd < 0) return -1;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
        fchmod(fd, 0600) || fcntl(fd, F_SETFD, FD_CLOEXEC)) { close(fd); return -1; }
    memset(&lock, 0, sizeof(lock)); lock.l_type = F_WRLCK; lock.l_whence = SEEK_SET;
    if (fcntl(fd, F_SETLK, &lock)) { close(fd); return -1; }
    return fd;
}
/* Kernel locks distinguish factory wired teardown from a responder crash in
 * active wireless media. Both locks must identify the same wired owner. */
static pid_t lock_owner(const char *path)
{
    int fd = open(path, O_RDWR); struct flock held;
    if (fd < 0) return errno == ENOENT ? 0 : -1;
    memset(&held, 0, sizeof(held)); held.l_type = F_WRLCK; held.l_whence = SEEK_SET;
    int status = fcntl(fd, F_GETLK, &held); close(fd);
    return status ? -1 : held.l_type == F_UNLCK ? 0 : held.l_pid;
}
static pid_t wired_owner(void)
{
    pid_t owner = lock_owner(default_lock_path("CARPLAY_DIO_OWNER_LOCK",
        "/ramdisk/var/run/.carplay_dio_owner.lock", "/mnt/persist/.carplay_dio_owner.lock"));
    pid_t priority = lock_owner(default_lock_path("CARPLAY_DIO_WIRED_PRIORITY_LOCK",
        "/ramdisk/var/run/.carplay_dio_wired_priority.lock", "/mnt/persist/.carplay_dio_wired_priority.lock"));
    return owner > 1 && owner == priority ? owner : 0;
}

/* SI's identity-less CarPlay cleanup ends with a global `slay mdnsd`. While
 * this runtime supervises discovery it publishes its pid here so that callback
 * can leave the responder alone. The marker is a courtesy to a script, never
 * an authority for this process: a stale one names a dead pid and is ignored. */
static const char *marker_path(void)
{
    return value("CP_MDNS_MARKER", "/tmp/carplay_mdns_managed");
}
static void marker_clear(void) { (void)unlink(marker_path()); }
static void marker_publish(void)
{
    char text[32];
    int length = snprintf(text, sizeof(text), "%ld\n", (long)getpid());
    int fd = open(marker_path(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    int complete = length > 0 && write(fd, text, (size_t)length) == (ssize_t)length;
    close(fd);
    if (!complete) marker_clear();
}

/* 0.8.4: the responder's own endpoint (CP_MDNS_RUN_DIR set and
 * DNSSD_UDS_PATH inside it). */
static int owned;
static char own_socket[256], own_pidfile[256], own_record[256];
static pid_t read_pid(const char *path)
{
    char text[32]; char *end;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    ssize_t n = read(fd, text, sizeof(text) - 1); close(fd);
    if (n <= 0) return 0;
    text[n] = 0;
    long v = strtol(text, &end, 10);
    return v > 1 && (*end == '\n' || !*end) ? (pid_t)v : 0;
}
static pid_t own_pid(void) { return read_pid(own_pidfile); }
static int alive(pid_t pid) { return pid > 1 && (kill(pid, 0) == 0 || errno == EPERM); }
static void own_record_child(pid_t pid)
{
    char text[32];
    if (!owned) return;
    int length = snprintf(text, sizeof(text), "%ld\n", (long)pid);
    int fd = open(own_record, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    if (length <= 0 || write(fd, text, (size_t)length) != (ssize_t)length) { close(fd); (void)unlink(own_record); return; }
    close(fd);
}
/* Files of a live process are never removed. */
static void own_clear(const char *why)
{
    if (!owned) return;
    if (!alive(read_pid(own_record))) (void)unlink(own_record);
    if (alive(own_pid())) return;
    int a = unlink(own_socket) == 0, b = unlink(own_pidfile) == 0;
    if (a || b) say("mDNS %s: removed%s%s", why, a ? " socket" : "", b ? " pid file" : "");
}
static int gone(pid_t pid, int milliseconds)
{
    uint64_t end = now_ms() + (unsigned)milliseconds;
    do {
        if (!alive(pid)) return 1;
        (void)poll(NULL, 0, 20);
    } while (now_ms() && now_ms() < end);
    return !alive(pid);
}
/* The probe did not get an answer and no child of this runtime holds the
 * endpoint. 1: the endpoint is free for a new responder. */
static int own_heal(int status)
{
    pid_t pid = own_pid();
    if (alive(pid)) {
        if (read_pid(own_record) != pid) {
            say("mDNS probe status=%d; endpoint pid=%ld was not started by this runtime; left alone", status, (long)pid);
            return 0;
        }
        say("mDNS probe status=%d; stopping unresponsive responder pid=%ld", status, (long)pid);
        (void)kill(pid, SIGTERM);
        if (!gone(pid, 3000)) {
            (void)kill(pid, SIGKILL);
            if (!gone(pid, 1000)) { say("mDNS responder pid=%ld did not stop", (long)pid); return 0; }
        }
    }
    own_clear("stale endpoint");
    return 1;
}

int main(int argc, char **argv)
{
    if (argc > 2 || !now_ms()) return 78;
    const char *home = value("H", "/mnt/app/root/hooks");
    /* No argument: supervise the installed bootstrap daemon. */
    char default_program[512];
    if (snprintf(default_program, sizeof(default_program), "%s/wireless-daemon", home) >= (int)sizeof(default_program)) return 78;
    const char *program = argc == 2 ? argv[1] : default_program;
    const char *si_endpoint = getenv("CP_SI_CONTROL");
    int si_mode = si_endpoint != NULL;
    if (si_mode && (si_endpoint[0] != '/' || strlen(si_endpoint)>100 ||
                    strstr(program, "wireless_dio_supervisor"))) return 78;
    struct sigaction action;
    memset(&action, 0, sizeof(action)); action.sa_handler = stop_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL); sigaction(SIGINT, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
    char default_probe[512];
    if (snprintf(default_probe, sizeof(default_probe), "%s/mdns_probe", home) >= (int)sizeof(default_probe)) return 78;
    const char *check = value("CP_MDNS_PROBE", default_probe);
    const char *binary = value("CP_MDNS_BINARY", "/mnt/app/armle/usr/sbin/mdnsd");
    int deadline = number("CP_MDNS_READY_MS", 8000, 500, 30000);
    int probe_ms = number("CP_MDNS_PROBE_MS", 1000, 100, 3000);
    int health_ms = number("CP_MDNS_HEALTH_MS", 5000, 200, 30000);
    const char *run_dir = getenv("CP_MDNS_RUN_DIR"), *uds = getenv("DNSSD_UDS_PATH");
    size_t dir_length = run_dir ? strlen(run_dir) : 0;
    owned = dir_length > 1 && run_dir[0] == '/' && uds && !strncmp(uds, run_dir, dir_length) &&
        uds[dir_length] == '/' && strlen(uds) < sizeof(own_socket) &&
        snprintf(own_socket, sizeof(own_socket), "%s", uds) > 0 &&
        snprintf(own_pidfile, sizeof(own_pidfile), "%s/mdnsd.pid", run_dir) < (int)sizeof(own_pidfile) &&
        snprintf(own_record, sizeof(own_record), "%s/runtime-child", run_dir) < (int)sizeof(own_record);
    /* Start-up and (owned) health probes: a cold libdns_sd load under boot
     * load can pass 1 s. */
    int start_probe_ms = owned ? number("CP_MDNS_START_PROBE_MS", 3000, 100, 8000) : probe_ms;
    int misses = 0;
    int stop_ms = number("CP_RUNTIME_STOP_MS", 25000, 1000, 60000);
    int lock = runtime_lock(default_lock_path("CP_MDNS_LOCK",
        "/ramdisk/var/run/.carplay_mdns_runtime.lock", "/mnt/persist/.carplay_mdns_runtime.lock"));
    if (lock < 0) { say("runtime already owned or lock unavailable"); return 75; }
    pid_t mdns = -1, child = -1;
    int result = 1, status = 0;
    pid_t handoff = 0;
restart:
    result = 1; handoff = 0; misses = 0;
    if (access(check, X_OK) || access(program, X_OK)) goto done;
    handoff = si_mode ? 0 : wired_owner();
    if (handoff > 1) goto done;
    int ready = probe(check, start_probe_ms);
    if (stopping) goto done;
    if (ready && ready != 2 && owned) {
        /* 124 (no answer in time), 3 (socket, nobody listening) or 1. */
        if (mdns > 0 && !reaped(&mdns, &status)) {
            long old = (long)mdns;
            say("owned mDNS child=%ld does not answer (probe status=%d); stopping it", old, ready);
            if (stop_child(&mdns, 3000, 1, &status)) goto done;
            say_exit("mDNS child", old, status);
            own_clear("after stop");
            ready = 2;
        } else if (own_heal(ready)) ready = 2;
    }
    if (!ready) say(mdns > 0 ? "owned mDNS remains ready" : "mDNS adopted; external responder preserved");
    else if (ready == 2) {
        if (mdns > 0 && !reaped(&mdns, &status)) goto done;
        const char *dir = value("CP_MDNS_RUN_DIR", "/var/run/mdnsd");
        struct stat st;
        if (stat(dir, &st) && (errno != ENOENT || mkdir(dir, 0755) || stat(dir, &st))) {
            say("mDNS run directory unavailable"); goto done;
        }
        if (!S_ISDIR(st.st_mode) || access(binary, X_OK)) {
            say("mDNS directory/binary invalid"); goto done;
        }
        mdns = launch(binary, 1);
        if (mdns < 0) goto done;
        long started = (long)mdns;
        own_record_child(mdns);
        say("mDNS child=%ld starting", started);
        uint64_t begin = now_ms(), end = begin + (unsigned)deadline;
        int last = -1;
        while (!stopping && now_ms() && now_ms() < end) {
            if (reaped(&mdns, &status)) { say_exit("mDNS child", started, status); goto done; }
            ready = probe(check, start_probe_ms);
            if (ready != last) {
                say("mDNS probe status=%d after %llu ms", ready, (unsigned long long)(now_ms() - begin));
                last = ready;
            }
            if (!ready) break;
            if (ready != 2 && !owned) goto done;
            (void)poll(NULL, 0, 100);
        }
        if (reaped(&mdns, &status)) { say_exit("mDNS child", started, status); goto done; }
        if (stopping) goto done;
        if (ready) { say("mDNS not ready after %d ms (probe status=%d)", deadline, ready); goto done; }
        say("mDNS ready via IPC after %llu ms", (unsigned long long)(now_ms() - begin));
    } else {
        say("mDNS IPC unknown/unresponsive status=%d; no responder started", ready);
        goto done;
    }
    if (setenv("CP_MDNS_MANAGED", "1", 1) ||
        setenv("CP_MDNS_BINARY", binary, 1)) goto done;
    marker_publish();
    if (child <= 0) {
        child = launch(program, 0);
        if (child < 0) goto done;
        say("%s child=%ld", si_mode ? "bootstrap" : "supervisor", (long)child);
    }
    uint64_t next = now_ms() + (unsigned)health_ms;
    result = 0;
    while (!stopping) {
        long running = (long)child;
        if (reaped(&child, &status)) {
            result = status != -1 && WIFEXITED(status) ? WEXITSTATUS(status) : 1;
            say_exit(si_mode ? "bootstrap child" : "supervisor child", running, status);
            break;
        }
        handoff = si_mode ? 0 : wired_owner();
        if (handoff > 1) { result = 0; break; }
        long responder = (long)mdns;
        if (mdns > 0 && reaped(&mdns, &status)) {
            say_exit("mDNS child", responder, status);
            own_clear("after exit");
            if (si_mode) {
                say("restoring mDNS; SI bootstrap retained");
                goto restart;
            }
            handoff = wired_owner();
            say("owned mDNS exited"); result = 1; break;
        }
        if (!now_ms()) { result = 1; break; }
        if (now_ms() >= next) {
            int health = probe(check, start_probe_ms);
            if (health && owned && si_mode) {
                if (health != 2 && ++misses < 2) {
                    say("mDNS health probe status=%d; checking again", health);
                    next = now_ms() + 1000;
                    continue;
                }
                say("mDNS IPC lost status=%d; restoring mDNS, SI bootstrap retained", health);
                goto restart;
            }
            if (health) {
                if (si_mode && health == 2) goto restart;
                handoff = wired_owner();
                say("mDNS IPC lost status=%d", health); result = 1; break;
            }
            misses = 0;
            next = now_ms() + (unsigned)health_ms;
        }
        (void)poll(NULL, 0, 100);
    }
done:
    /* From here discovery is no longer supervised (shutdown, failure, or a
     * factory wired owner): the stock cleanup may act as it always did. */
    marker_clear();
    /* The DIO supervisor may refuse to stop while a session is still active.
     * In that case keep mDNS alive and do not force-kill the supervisor. */
    if (child > 0 && stop_child(&child, stop_ms, 0, &status)) {
        say("supervisor did not finish; mDNS preserved for recovery");
        result = 1;
    } else {
        if (handoff > 1) {
            say("wired owner active; wireless supervisor suspended");
            /* A connected wired owner may remain indefinitely. This is an
             * interruptible supervision state, with no child wait or IPC. */
            pid_t priority;
            do {
                if (mdns > 0) (void)reaped(&mdns, &status);
                priority = lock_owner(default_lock_path("CARPLAY_DIO_WIRED_PRIORITY_LOCK",
                    "/ramdisk/var/run/.carplay_dio_wired_priority.lock", "/mnt/persist/.carplay_dio_wired_priority.lock"));
                if (!stopping && priority > 0) (void)poll(NULL, 0, 100);
            } while (!stopping && priority > 0);
            if (mdns > 0) (void)reaped(&mdns, &status);
            if (stopping) { result = mdns > 0 ? 1 : 0; goto finish; }
            if (priority < 0 || lock_owner(default_lock_path("CARPLAY_DIO_OWNER_LOCK",
                    "/ramdisk/var/run/.carplay_dio_owner.lock", "/mnt/persist/.carplay_dio_owner.lock")) != 0)
                goto finish;
            say("wired release; restoring mDNS and supervisor");
            goto restart;
        }
        /* A supervisor can leave an owner after refusing QUIESCE.
         * Preserve discovery if an owner lock is still held. */
        const char *owner_path = default_lock_path("CARPLAY_DIO_OWNER_LOCK",
            "/ramdisk/var/run/.carplay_dio_owner.lock", "/mnt/persist/.carplay_dio_owner.lock");
        int fd = open(owner_path, O_RDWR); struct flock held;
        memset(&held, 0, sizeof(held)); held.l_type = F_WRLCK; held.l_whence = SEEK_SET;
        int busy = fd < 0 ? errno != ENOENT :
            (fcntl(fd, F_GETLK, &held) || held.l_type != F_UNLCK);
        if (fd >= 0) close(fd);
        if (busy) {
            say("owner remains; mDNS preserved for recovery");
            result = 1;
        } else {
            long responder = (long)mdns;
            if (stop_child(&mdns, 3000, 1, &status)) result = 1;
            else {
                if (responder > 0) say_exit("mDNS child", responder, status);
                own_clear("after stop");
            }
        }
    }
finish:
    close(lock);
    say("exit=%d", result);
    return result;
}
