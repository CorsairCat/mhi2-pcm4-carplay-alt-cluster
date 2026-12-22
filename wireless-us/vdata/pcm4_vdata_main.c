/*
 * pcm4-vdata: serves PCM4 Vehicle Data (docs/VEHICLE_DATA_PROTOCOL.md) to a phone app.
 *
 * Transports (same protocol on all, pcm4_vdata.c):
 *  - TCP on the car's Wi-Fi (wireless CarPlay network, uap0), port 28510 by default.
 *    A plain app socket: no External Accessory entitlement, no MFi on the app side.
 *    PF admits it on uap0 only (pcm4ac-firewall.rules). A21: a request starting "GET " gets
 *    the web dashboard instead (pcm4_vdata_http.c; same key and HMAC).
 *  - A21: a Unix socket (--unix PATH) for the wireless daemon, which relays the iAP2
 *    External Accessory sessions for local.pcm4.vdata it gets on the Wi-Fi CarPlay link.
 *    Pairing follows the Wi-Fi rules there.
 *  - iAP2 External Accessory sessions for protocol local.pcm4.vdata on the wired link,
 *    through the stock mm-ipod driver and libiap2client (iap2_eap_open/send/recv/close),
 *    the way stock dio_manager serves the EXLAP protocols. The iap2.cfg overlay
 *    (pcm4ac-iap2-align.sh) declares the protocol.
 *
 * Pairing: a random 32-byte key in STATE/vdata.key. The cable may always receive it; Wi-Fi
 * only before the first pairing, or within 10 minutes of STATE/vdata-pair.open being touched.
 * STATE/vdata.reset makes a new key at start (every paired app must pair again).
 *
 * Logs carry counts only: no addresses, names or keys.
 */
#define _GNU_SOURCE
#include "pcm4_vdata.h"
#include "pcm4_vdata_http.h"

#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#ifdef __QNX__
#include <sys/siginfo.h>
#endif

#define MAX_CLIENTS 4                /* TCP */
#define MAX_UNIX 2                   /* daemon EA relays */
#define SLOTS (MAX_CLIENTS + MAX_UNIX)
#define HELLO_TIMEOUT_MS 15000u
#define HTTP_TIMEOUT_MS 5000u
#define PAIR_WINDOW_S 600
#define EAP_RETRY_MS 1000u

typedef struct {
    int fd;                      /* TCP or Unix socket, or -1 */
    int unix_s;                  /* 1: a daemon EA relay on the Unix socket */
    void *eap;                   /* libiap2client EAP handle, or NULL */
    uint64_t opened_ms;
    int http;                    /* 1: this TCP connection is a web request */
    int announced;               /* the PVD session was logged */
    size_t req_fill;
    char req[PVD_HTTP_REQUEST_MAX];
    pvd_session_t s;
} client_t;

static FILE *logf;
static volatile sig_atomic_t stop_requested;
static char key_path[256], paired_path[256], window_path[256], reset_path[256];
static client_t clients[SLOTS + 1];              /* the last slot is the wired EAP session */
static pvd_http_t web;
static char web_out[PVD_HTTP_RESPONSE_MAX];

static void logline(const char *fmt, ...)
{
    va_list ap;
    time_t now = time(NULL);
    struct tm tm;
    char stamp[32];
    if (!logf) return;
    localtime_r(&now, &tm);
    strftime(stamp, sizeof(stamp), "%H:%M:%S", &tm);
    fprintf(logf, "%s ", stamp);
    va_start(ap, fmt);
    vfprintf(logf, fmt, ap);
    va_end(ap);
    fputc('\n', logf);
    fflush(logf);
}

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static void on_signal(int sig) { (void)sig; stop_requested = 1; }

/* ---------------- key store ---------------- */

static int random_bytes(void *ctx, uint8_t *out, size_t n)
{
    int fd = open("/dev/urandom", O_RDONLY);
    size_t got = 0;
    (void)ctx;
    if (fd < 0) fd = open("/dev/random", O_RDONLY);
    if (fd < 0) return -1;
    while (got < n) {
        ssize_t r = read(fd, out + got, n - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    return got == n ? 0 : -1;
}

static int load_key(void *ctx, uint8_t out[PVD_KEY])
{
    int fd = open(key_path, O_RDONLY);
    ssize_t n;
    (void)ctx;
    if (fd < 0) return -1;
    n = read(fd, out, PVD_KEY);
    close(fd);
    return n == (ssize_t)PVD_KEY ? 0 : -1;
}

static int ensure_key(void)
{
    uint8_t key[PVD_KEY];
    char tmp[300];
    int fd;
    if (access(reset_path, F_OK) == 0) {
        unlink(key_path);
        unlink(paired_path);
        unlink(reset_path);
        logline("pairing reset: new key, every app pairs again");
    }
    if (load_key(NULL, key) == 0) {
        memset(key, 0, sizeof(key));
        return 0;
    }
    if (random_bytes(NULL, key, sizeof(key)) != 0) return -1;
    snprintf(tmp, sizeof(tmp), "%s.new", key_path);
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0 || write(fd, key, sizeof(key)) != (ssize_t)sizeof(key)) {
        if (fd >= 0) close(fd);
        memset(key, 0, sizeof(key));
        return -1;
    }
    fsync(fd);
    close(fd);
    memset(key, 0, sizeof(key));
    unlink(paired_path);
    if (rename(tmp, key_path) != 0) return -1;
    logline("new pairing key created");
    return 0;
}

static int pairing_open(void *ctx)
{
    client_t *c = (client_t *)ctx;
    struct stat st;
    long long age;
    if (c->s.wired) return 1;
    if (access(paired_path, F_OK) != 0) return 1;
    if (stat(window_path, &st) != 0) return 0;
    age = (long long)time(NULL) - (long long)st.st_mtime;
    return age >= 0 && age < PAIR_WINDOW_S;
}

static void paired(void *ctx)
{
    int fd = open(paired_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    (void)ctx;
    if (fd >= 0) close(fd);
    unlink(window_path);
}

static void session_log(void *ctx, const char *line)
{
    client_t *c = (client_t *)ctx;
    logline("%s: %s", c->eap ? "cable" : c->unix_s ? "wifi-ea" : c->http ? "web" : "wifi", line);
}

/* ---------------- TCP ---------------- */

static int tcp_send(void *ctx, const uint8_t *frame, size_t len)
{
    client_t *c = (client_t *)ctx;
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(c->fd, frame + off, len - off, 0);
        if (n > 0) {
            off += (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        return -1;                                  /* EAGAIN too: a stalled reader is dropped */
    }
    return 0;
}

static void close_client(client_t *c, const char *why)
{
    if (!c->http)
        logline("%s session closed (%s; %u data frames)", c->eap ? "cable" : c->unix_s ? "wifi-ea" : "wifi", why,
                c->s.data_frames);
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
    c->eap = NULL;
    c->http = 0;
    c->announced = 0;
    c->req_fill = 0;
}

static int listen_tcp(const char *addr, int port)
{
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0), on = 1;
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, addr, &sa.sin_addr) != 1 || bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 ||
        listen(fd, 4) != 0) {
        close(fd);
        return -1;
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    return fd;
}

static int listen_unix(const char *path)
{
    struct sockaddr_un sa;
    int fd;
    mode_t old;
    if (strlen(path) >= sizeof(sa.sun_path)) return -1;
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strcpy(sa.sun_path, path);
    unlink(path);
    old = umask(077);                                 /* root's daemon only */
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(fd, 2) != 0) {
        umask(old);
        close(fd);
        return -1;
    }
    umask(old);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    return fd;
}

/* ---------------- web dashboard ---------------- */

/* Sends a whole response and closes: the socket blocks for at most 2 s. */
static void web_reply(client_t *c, size_t len)
{
    struct timeval tv = { 2, 0 };
    size_t off = 0;
    fcntl(c->fd, F_SETFL, fcntl(c->fd, F_GETFL) & ~O_NONBLOCK);
    setsockopt(c->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    while (off < len) {
        ssize_t n = send(c->fd, web_out + off, len - off, 0);
        if (n > 0) off += (size_t)n;
        else if (n < 0 && errno == EINTR) continue;
        else break;
    }
    close_client(c, "web");
}

/* ---------------- wired EAP (stock libiap2client) ---------------- */

typedef void *(*eap_open_fn)(const char *device, const char *protocol, int flags);
typedef int (*eap_send_fn)(void *h, const void *buf, size_t len);
typedef int (*eap_recv_fn)(void *h, void *buf, size_t len);
typedef void (*eap_close_fn)(void *h);
typedef int (*eap_event_arm_fn)(void *h, const void *event);

static struct {
    eap_open_fn open;
    eap_send_fn send;
    eap_recv_fn recv;
    eap_close_fn close;
    eap_event_arm_fn arm;
} eap;

static int bind_eap(void)
{
    void *lib = dlopen("libiap2client.so.1", RTLD_NOW);
    if (!lib) return 0;
    eap.open = (eap_open_fn)dlsym(lib, "iap2_eap_open");
    eap.send = (eap_send_fn)dlsym(lib, "iap2_eap_send");
    eap.recv = (eap_recv_fn)dlsym(lib, "iap2_eap_recv");
    eap.close = (eap_close_fn)dlsym(lib, "iap2_eap_close");
    eap.arm = (eap_event_arm_fn)dlsym(lib, "iap2_eap_event_arm");
    return eap.open && eap.send && eap.recv && eap.close && eap.arm;
}

static int eap_send_frame(void *ctx, const uint8_t *frame, size_t len)
{
    client_t *c = (client_t *)ctx;
    return eap.send(c->eap, frame, len) == 0 ? 0 : -1;
}

/* 1 when the EAP handle has input (ionotify poll-arm with a no-op event). Host tests load
 * a fake libiap2client whose arm ignores the event. */
static int eap_readable(void *h)
{
#ifdef __QNX__
    struct sigevent ev;
    SIGEV_NONE_INIT(&ev);
    return eap.arm(h, &ev) == 1;
#else
    return eap.arm(h, NULL) == 1;
#endif
}

/* ---------------- main loop ---------------- */

static void start_session(client_t *c, int wired)
{
    pvd_host_t host;
    memset(&host, 0, sizeof(host));
    host.ctx = c;
    host.send = wired ? eap_send_frame : tcp_send;
    host.random = random_bytes;
    host.key = load_key;
    host.pairing_open = pairing_open;
    host.paired = paired;
    host.log = session_log;
    pvd_session_init(&c->s, &host, wired);
    c->opened_ms = now_ms();
}

static int read_snapshot(const char *path, pvd_snapshot_t *out)
{
    uint8_t buf[PVD2_HEADER + 4u * PVD_MAX_SIGNALS + 1];
    ssize_t n;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    n = read(fd, buf, sizeof(buf));
    close(fd);
    return n > 0 && pvd_parse_snapshot(buf, (size_t)n, out);
}

int main(int argc, char **argv)
{
    const char *snapshot = PVD2_DEFAULT_FILE, *state = "/mnt/persist/pcm4-wireless", *bind_addr = "0.0.0.0";
    const char *protocol = "local.pcm4.vdata", *unix_path = NULL;
    const char *devices[] = { "/dev/ipod0", "/dev/ipod1" };
    int port = 28510, listen_fd, unix_fd = -1, i, eap_ok = 0, ndev = 2;
    unsigned unix_accepted = 0, web_requests = 0;
    unsigned eap_failures = 0, accepted = 0;
    uint64_t eap_retry = 0;
    pvd_snapshot_t snap, sendable;
    int have_snap = 0, stale_logged = 0;
    uint32_t snap_seq = 0;
    uint64_t snap_changed = 0;

    for (i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--file")) snapshot = argv[i + 1];
        else if (!strcmp(argv[i], "--state")) state = argv[i + 1];
        else if (!strcmp(argv[i], "--bind")) bind_addr = argv[i + 1];
        else if (!strcmp(argv[i], "--port")) port = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--eap")) protocol = argv[i + 1];
        else if (!strcmp(argv[i], "--log")) logf = fopen(argv[i + 1], "a");
        else if (!strcmp(argv[i], "--unix")) unix_path = argv[i + 1];
        else if (!strcmp(argv[i], "--eap-dev")) { devices[0] = argv[i + 1]; ndev = 1; }
    }
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGPIPE, SIG_IGN);
    snprintf(key_path, sizeof(key_path), "%s/vdata.key", state);
    snprintf(paired_path, sizeof(paired_path), "%s/vdata.paired", state);
    snprintf(window_path, sizeof(window_path), "%s/vdata-pair.open", state);
    snprintf(reset_path, sizeof(reset_path), "%s/vdata.reset", state);
    if (pvd_catalog_count > PVD_MAX_SIGNALS) return 70;
    if (ensure_key() != 0) {
        logline("no pairing key (state %s not writable?)", state);
        return 73;
    }
    for (i = 0; i <= SLOTS; i++) clients[i].fd = -1;
    for (i = MAX_CLIENTS; i < SLOTS; i++) clients[i].unix_s = 1;
    listen_fd = port > 0 ? listen_tcp(bind_addr, port) : -1;
    if (port > 0 && listen_fd < 0) logline("TCP port %d not available (errno %d)", port, errno);
    if (unix_path && strcmp(unix_path, "off") != 0) {
        unix_fd = listen_unix(unix_path);
        if (unix_fd < 0) logline("Unix socket not available (errno %d)", errno);
    }
    if (strcmp(protocol, "off") != 0) eap_ok = bind_eap();
    logline("started: catalog %u signals hash %08x, tcp %s, web %s, wifi-ea %s, cable %s, paired before %s",
            pvd_catalog_count, (unsigned)pvd_catalog_hash(), listen_fd >= 0 ? "on" : "off",
            listen_fd >= 0 ? "on" : "off", unix_fd >= 0 ? "on" : "off", eap_ok ? "on" : "off",
            access(paired_path, F_OK) == 0 ? "yes" : "no");

    while (!stop_requested) {
        fd_set rd;
        struct timeval tv = { 0, 50000 };
        int maxfd = -1;
        uint64_t now;
        client_t *w = &clients[SLOTS];

        FD_ZERO(&rd);
        if (listen_fd >= 0) { FD_SET(listen_fd, &rd); maxfd = listen_fd; }
        if (unix_fd >= 0) { FD_SET(unix_fd, &rd); if (unix_fd > maxfd) maxfd = unix_fd; }
        for (i = 0; i < SLOTS; i++)
            if (clients[i].fd >= 0) { FD_SET(clients[i].fd, &rd); if (clients[i].fd > maxfd) maxfd = clients[i].fd; }
        if (select(maxfd + 1, &rd, NULL, NULL, &tv) < 0 && errno != EINTR) usleep(50000);
        now = now_ms();

        if (listen_fd >= 0 && FD_ISSET(listen_fd, &rd)) {
            int fd = accept(listen_fd, NULL, NULL);
            if (fd >= 0) {
                int on = 1;
                for (i = 0; i < MAX_CLIENTS && clients[i].fd >= 0; i++) {}
                if (i == MAX_CLIENTS) {
                    close(fd);
                    logline("wifi connection refused: %d sessions open", MAX_CLIENTS);
                } else {
                    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
                    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
                    clients[i].fd = fd;
                    clients[i].eap = NULL;
                    clients[i].http = 0;
                    clients[i].req_fill = 0;
                    start_session(&clients[i], 0);
                    ++accepted;              /* logged with the first PVD frame; web requests are counted */
                }
            }
        }
        if (unix_fd >= 0 && FD_ISSET(unix_fd, &rd)) {
            int fd = accept(unix_fd, NULL, NULL);
            if (fd >= 0) {
                for (i = MAX_CLIENTS; i < SLOTS && clients[i].fd >= 0; i++) {}
                if (i == SLOTS) {
                    close(fd);
                    logline("wifi-ea connection refused: %d sessions open", MAX_UNIX);
                } else {
                    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
                    clients[i].fd = fd;
                    clients[i].eap = NULL;
                    clients[i].http = 0;
                    start_session(&clients[i], 0);
                    logline("wifi-ea session %u opened (CarPlay Wi-Fi External Accessory)", ++unix_accepted);
                }
            }
        }
        for (i = 0; i < SLOTS; i++) {
            client_t *c = &clients[i];
            if (c->fd < 0) continue;
            if (FD_ISSET(c->fd, &rd)) {
                uint8_t buf[2048];
                ssize_t n = recv(c->fd, buf, sizeof(buf), 0);
                if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) { close_client(c, "peer closed"); continue; }
                if (n > 0 && !c->unix_s && c->s.phase == PVD_S_HELLO && c->s.rx_fill == 0 &&
                    (c->http || (c->req_fill == 0 && pvd_http_detect(buf, (size_t)n)))) {
                    if (!c->http && (++web_requests == 1 || web_requests % 1000 == 0))
                        logline("web requests: %u", web_requests);
                    c->http = 1;
                    if (c->req_fill + (size_t)n > sizeof(c->req)) { close_client(c, "web request too large"); continue; }
                    memcpy(c->req + c->req_fill, buf, (size_t)n);
                    c->req_fill += (size_t)n;
                    if (pvd_http_complete(c->req, c->req_fill)) {
                        int stale = !have_snap || now - snap_changed > 2000u;
                        size_t len = pvd_http_handle(&web, &c->s.host, have_snap ? &snap : NULL, stale, now,
                                                     c->req, c->req_fill, web_out, sizeof(web_out));
                        web_reply(c, len);
                    }
                    continue;
                }
                if (n > 0 && !c->unix_s && !c->announced) {
                    c->announced = 1;
                    logline("wifi connection %u accepted", accepted);
                }
                if (n > 0 && pvd_session_feed(&c->s, buf, (size_t)n) != 0) { close_client(c, "protocol"); continue; }
            }
            /* opened_ms can be later than now (accepted after the clock was read this round) */
            if (now <= c->opened_ms) continue;
            if (c->http && now - c->opened_ms > HTTP_TIMEOUT_MS) close_client(c, "web timeout");
            else if (!c->http && c->s.phase != PVD_S_READY && now - c->opened_ms > HELLO_TIMEOUT_MS)
                close_client(c, "no authentication");
        }

        /* Wired EAP: claim a session the phone started for our protocol. */
        if (eap_ok && !w->eap && now >= eap_retry) {
            eap_retry = now + EAP_RETRY_MS;
            for (i = 0; i < ndev && !w->eap; i++) {
                char path[64];
                if (access(devices[i], F_OK) != 0) continue;
                w->eap = eap.open(devices[i], protocol, 0);
                if (w->eap) {
                    w->fd = -1;
                    start_session(w, 1);
                    logline("cable session opened on %s", devices[i]);
                    eap_failures = 0;
                } else if (eap_failures++ == 0) {
                    snprintf(path, sizeof(path), "%s/eap/%s", devices[i], protocol);
                    logline("no cable session yet (%s: errno %d)", path, errno);
                }
            }
        }
        if (w->eap) {
            int guard = 8;
            while (guard-- > 0 && w->eap && eap_readable(w->eap)) {
                uint8_t buf[2048];
                int n = eap.recv(w->eap, buf, sizeof(buf));
                if (n <= 0) {
                    eap.close(w->eap);
                    close_client(w, "cable session ended");
                    break;
                }
                if (pvd_session_feed(&w->s, buf, (size_t)n) != 0) {
                    eap.close(w->eap);
                    close_client(w, "protocol");
                }
            }
        }

        /* Data. A file the HMI stopped writing is sent as all-invalid after 2 s. */
        if (read_snapshot(snapshot, &snap)) {
            if (!have_snap) logline("vehicle data file present: %u signals, valid %u", snap.count,
                                    (unsigned)__builtin_popcountll(snap.valid));
            if (!have_snap || snap.seq != snap_seq) snap_changed = now;
            have_snap = 1;
            snap_seq = snap.seq;
        }
        if (!have_snap) continue;
        sendable = snap;
        if (now - snap_changed > 2000u) {
            sendable.valid = 0;
            if (!stale_logged) logline("vehicle data file stale: sending invalid");
            stale_logged = 1;
        } else {
            stale_logged = 0;
        }
        for (i = 0; i <= SLOTS; i++) {
            client_t *c = &clients[i];
            if ((c->fd < 0 && !c->eap) || c->http) continue;
            if (pvd_session_tick(&c->s, &sendable, now) != 0) {
                if (c->eap) eap.close(c->eap);
                close_client(c, "send failed");
            }
        }
    }
    for (i = 0; i <= SLOTS; i++) {
        if (clients[i].eap) eap.close(clients[i].eap);
        if (clients[i].fd >= 0 || clients[i].eap) close_client(&clients[i], "stopping");
    }
    if (listen_fd >= 0) close(listen_fd);
    if (unix_fd >= 0) {
        close(unix_fd);
        unlink(unix_path);
    }
    logline("stopped");
    return 0;
}
