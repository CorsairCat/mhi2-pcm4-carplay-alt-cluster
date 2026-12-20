/*
 * pcm4-exlap-probe: one read-only look at the stock EXLAP server (rdiserver, TCP 25010 on the
 * local interface), to learn which vehicle URLs and auth groups this firmware offers.
 *
 *   Protocol (capabilities) -> Dir (all URLs) -> Authenticate challenge (realm/groups only)
 *   -> Subscribe to at most 12 allow-listed vehicle URLs for 10 s -> Unsubscribe, Bye.
 *
 * Never subscribes to or prints identity or position: URLs naming ident/VIN/position/
 * location/GPS/coordinates/address/phone/name are skipped. Any 17-char VIN-like token and the
 * nonce of the challenge are redacted. Each line is truncated. Output: --log FILE.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MAX_URLS 400
#define MAX_SUBS 12
#define LINE_MAX_OUT 240

static FILE *out;
static char urls[MAX_URLS][96];
static int url_count;

static const char *deny[] = { "ident", "vin", "position", "location", "gps", "coordinate", "latitude",
                              "longitude", "address", "phone", "name", "contact", "destination", "route",
                              "key", "user", NULL };
static const char *allow[] = { "speed", "rpm", "engine", "oil", "coolant", "temperature", "gear", "accel",
                               "yaw", "steer", "fuel", "tank", "range", "mileage", "odometer", "torque",
                               "boost", "pressure", "battery", "voltage", "brake", "pedal", NULL };

static int has_ci(const char *s, const char *needle)
{
    size_t n = strlen(needle);
    for (; *s; s++)
        if (strncasecmp(s, needle, n) == 0) return 1;
    return 0;
}

static int contains_any(const char *s, const char **list)
{
    int i;
    for (i = 0; list[i]; i++)
        if (has_ci(s, list[i])) return 1;
    return 0;
}

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Redact VIN-like tokens (17 chars of [A-HJ-NPR-Z0-9] with a digit and a letter) and nonces. */
static void redact(char *s)
{
    size_t i, n = strlen(s);
    char *p;
    for (i = 0; i + 17 <= n; i++) {
        size_t j;
        int digit = 0, alpha = 0, ok = 1;
        if (i > 0 && isalnum((unsigned char)s[i - 1])) continue;
        for (j = 0; j < 17; j++) {
            char c = s[i + j];
            if (isdigit((unsigned char)c)) digit = 1;
            else if (isupper((unsigned char)c) && c != 'I' && c != 'O' && c != 'Q') alpha = 1;
            else { ok = 0; break; }
        }
        if (ok && digit && alpha && !isalnum((unsigned char)s[i + 17])) memset(s + i, '#', 17);
    }
    for (p = strstr(s, "nonce=\""); p; p = strstr(p + 1, "nonce=\"")) {
        char *q = p + 7;
        while (*q && *q != '"') *q++ = '#';
    }
}

static void logline(const char *tag, const char *text)
{
    char buf[LINE_MAX_OUT + 1];
    size_t i, n = strlen(text);
    if (n > LINE_MAX_OUT) n = LINE_MAX_OUT;
    for (i = 0; i < n; i++) buf[i] = (text[i] == '\n' || text[i] == '\r') ? ' ' : text[i];
    buf[n] = 0;
    redact(buf);
    fprintf(out, "%s %s%s\n", tag, buf, strlen(text) > LINE_MAX_OUT ? " ..." : "");
    fflush(out);
}

static int send_req(int fd, const char *xml)
{
    size_t off = 0, n = strlen(xml);
    while (off < n) {
        ssize_t w = send(fd, xml + off, n - off, 0);
        if (w <= 0) return -1;
        off += (size_t)w;
    }
    logline(">", xml);
    return 0;
}

/* Read until `ms` passes; hand each complete top-level element (<Rsp ...>, <Dat ...>, <Status ...>)
 * to `cb`. Returns bytes read, -1 on error. */
static char rx[262144];
static size_t rx_fill;

static int pump(int fd, int ms, void (*cb)(char *elem))
{
    long long end = mono_ms() + ms, left;
    int total = 0;
    for (;;) {
        fd_set rd;
        struct timeval tv;
        ssize_t n;
        left = end - mono_ms();
        if (left <= 0) break;
        tv.tv_sec = (long)(left / 1000);
        tv.tv_usec = (long)(left % 1000) * 1000;
        FD_ZERO(&rd);
        FD_SET(fd, &rd);
        if (select(fd + 1, &rd, NULL, NULL, &tv) <= 0) continue;
        if (rx_fill >= sizeof(rx) - 1) rx_fill = 0;           /* runaway element: drop */
        n = recv(fd, rx + rx_fill, sizeof(rx) - 1 - rx_fill, 0);
        if (n <= 0) return total ? total : -1;
        rx_fill += (size_t)n;
        rx[rx_fill] = 0;
        total += (int)n;
        for (;;) {
            static const char *tags[] = { "Rsp", "Dat", "Status", "Evt", NULL };
            char *start = strchr(rx, '<'), *end_tag = NULL, close[16];
            int t;
            if (!start) { rx_fill = 0; break; }
            for (t = 0; tags[t]; t++) {
                size_t l = strlen(tags[t]);
                if (!strncmp(start + 1, tags[t], l) && (start[1 + l] == ' ' || start[1 + l] == '>' || start[1 + l] == '/')) break;
            }
            if (!tags[t]) {
                char *next = strchr(start + 1, '<');
                if (!next) break;
                memmove(rx, next, rx_fill - (size_t)(next - rx) + 1);
                rx_fill -= (size_t)(next - rx);
                continue;
            }
            snprintf(close, sizeof(close), "</%s>", tags[t]);
            end_tag = strstr(start, close);
            if (end_tag) end_tag += strlen(close);
            else {
                char *gt = strchr(start, '>');
                if (gt && gt[-1] == '/') end_tag = gt + 1;
            }
            if (!end_tag) break;
            {
                char saved = *end_tag;
                *end_tag = 0;
                cb(start);
                *end_tag = saved;
            }
            memmove(rx, end_tag, rx_fill - (size_t)(end_tag - rx) + 1);
            rx_fill -= (size_t)(end_tag - rx);
        }
    }
    return total;
}

static void print_elem(char *e) { logline("<", e); }

static void collect_urls(char *e)
{
    char *p = e;
    while ((p = strstr(p, "url=\"")) != NULL) {
        char *q;
        p += 5;
        q = strchr(p, '"');
        if (!q) break;
        if (url_count < MAX_URLS && q - p < (long)sizeof(urls[0])) {
            memcpy(urls[url_count], p, (size_t)(q - p));
            urls[url_count][q - p] = 0;
            url_count++;
        }
        p = q;
    }
    logline("<", e);
}

static int dat_seen[MAX_SUBS];
static char subs[MAX_SUBS][96];
static int sub_count;

static void print_dat(char *e)
{
    int i;
    if (strncmp(e, "<Dat", 4) != 0) { logline("<", e); return; }
    for (i = 0; i < sub_count; i++) {
        char key[110];
        snprintf(key, sizeof(key), "url=\"%s\"", subs[i]);
        if (strstr(e, key)) {
            if (dat_seen[i]++ < 3) logline("<", e);
            return;
        }
    }
    logline("< (unmatched)", e);
}

int main(int argc, char **argv)
{
    const char *host = "127.0.0.1", *log = NULL;
    int port = 25010, fd, i, id = 1, wait_s = 0;
    struct sockaddr_in sa;
    char req[512];
    time_t now = time(NULL);

    for (i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--host")) host = argv[i + 1];
        else if (!strcmp(argv[i], "--port")) port = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--log")) log = argv[i + 1];
        else if (!strcmp(argv[i], "--delay")) wait_s = atoi(argv[i + 1]);
    }
    out = log ? fopen(log, "a") : stdout;
    if (!out) return 73;
    if (wait_s > 0) sleep((unsigned)wait_s);
    fprintf(out, "exlap probe %s", ctime(&now));
    fd = socket(AF_INET, SOCK_STREAM, 0);
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (fd < 0 || inet_pton(AF_INET, host, &sa.sin_addr) != 1 || connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        fprintf(out, "connect %s:%d failed: errno %d\n", host, port, errno);
        return 1;
    }
    fprintf(out, "connected %s:%d\n", host, port);

    snprintf(req, sizeof(req), "<Req id=\"%d\"><Protocol version=\"1\" returnCapabilities=\"true\"/></Req>\n", id++);
    if (send_req(fd, req) || pump(fd, 3000, print_elem) < 0) goto done;
    snprintf(req, sizeof(req), "<Req id=\"%d\"><Dir urlPattern=\"*\" fromEntry=\"1\" numOfEntries=\"%d\"/></Req>\n",
             id++, MAX_URLS);
    if (send_req(fd, req) || pump(fd, 4000, collect_urls) < 0) goto done;
    fprintf(out, "dir: %d urls\n", url_count);
    for (i = 0; i < url_count; i++) fprintf(out, "url %s%s\n", urls[i], contains_any(urls[i], deny) ? " (never read)" : "");
    snprintf(req, sizeof(req), "<Req id=\"%d\"><Authenticate phase=\"challenge\"/></Req>\n", id++);
    if (send_req(fd, req) || pump(fd, 2000, print_elem) < 0) goto done;

    for (i = 0; i < url_count && sub_count < MAX_SUBS; i++) {
        if (contains_any(urls[i], deny) || !contains_any(urls[i], allow)) continue;
        snprintf(subs[sub_count], sizeof(subs[0]), "%s", urls[i]);
        snprintf(req, sizeof(req), "<Req id=\"%d\"><Subscribe url=\"%s\" timeStamp=\"true\" interval=\"500\"/></Req>\n",
                 id++, urls[i]);
        sub_count++;
        if (send_req(fd, req)) goto done;
        if (pump(fd, 300, print_dat) < 0) goto done;
    }
    fprintf(out, "subscribed %d urls; listening 10 s\n", sub_count);
    (void)pump(fd, 10000, print_dat);
    for (i = 0; i < sub_count; i++) {
        fprintf(out, "updates %s %d\n", subs[i], dat_seen[i]);
        snprintf(req, sizeof(req), "<Req id=\"%d\"><Unsubscribe url=\"%s\"/></Req>\n", id++, subs[i]);
        if (send_req(fd, req)) break;
    }
    (void)pump(fd, 500, print_elem);
    snprintf(req, sizeof(req), "<Req id=\"%d\"><Bye/></Req>\n", id++);
    (void)send_req(fd, req);
    (void)pump(fd, 500, print_elem);
done:
    close(fd);
    fprintf(out, "exlap probe done\n");
    return 0;
}
