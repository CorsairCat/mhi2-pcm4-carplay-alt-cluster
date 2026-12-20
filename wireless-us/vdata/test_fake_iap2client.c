/* Host-test stand-in for the unit's libiap2client.so.1 (test_vdata_transports.py builds it
 * as libiap2client.so.1). iap2_eap_open connects to the Unix socket in FAKE_IAP2_SOCK,
 * where the test plays the phone app on the cable. Not shipped. */
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

typedef struct { int fd; } fake_eap_t;

void *iap2_eap_open(const char *device, const char *protocol, int flags)
{
    const char *path = getenv("FAKE_IAP2_SOCK");
    struct sockaddr_un sa;
    fake_eap_t *h;
    int fd;
    (void)device; (void)flags;
    if (!path || strcmp(protocol, "local.pcm4.vdata") || strlen(path) >= sizeof(sa.sun_path)) return NULL;
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return NULL;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strcpy(sa.sun_path, path);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) { close(fd); return NULL; }
    h = malloc(sizeof(*h));
    if (!h) { close(fd); return NULL; }
    h->fd = fd;
    return h;
}

int iap2_eap_send(void *h, const void *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(((fake_eap_t *)h)->fd, (const char *)buf + off, len - off);
        if (n <= 0) return -1;
        off += (size_t)n;
    }
    return 0;
}

int iap2_eap_recv(void *h, void *buf, size_t len)
{
    return (int)read(((fake_eap_t *)h)->fd, buf, len);
}

void iap2_eap_close(void *h)
{
    close(((fake_eap_t *)h)->fd);
    free(h);
}

int iap2_eap_event_arm(void *h, const void *event)
{
    struct pollfd p;
    (void)event;
    p.fd = ((fake_eap_t *)h)->fd;
    p.events = POLLIN;
    p.revents = 0;
    return poll(&p, 1, 0) == 1 ? 1 : 0;
}
