/* pcm4-vdata web dashboard - see pcm4_vdata_http.h. */
#include "pcm4_vdata_http.h"
#include "pcm4_vdata_dashboard.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define NONCE_LIFE_MS 30000u
#define TOKEN_IDLE_MS 60000u
#define AUTH_FAILURES_MAX 5u
#define AUTH_LOCK_MS 60000u

int pvd_http_detect(const uint8_t *buf, size_t len)
{
    static const char get[] = "GET ";
    size_t n = len < 4 ? len : 4;
    return n > 0 && memcmp(buf, get, n) == 0;
}

int pvd_http_complete(const char *req, size_t len)
{
    size_t i;
    for (i = 3; i < len; i++)
        if (req[i - 3] == '\r' && req[i - 2] == '\n' && req[i - 1] == '\r' && req[i] == '\n') return 1;
    return 0;
}

/* ---------------- small helpers ---------------- */

static void to_hex(const uint8_t *p, size_t n, char *out)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;
    for (i = 0; i < n; i++) {
        out[2 * i] = digits[p[i] >> 4];
        out[2 * i + 1] = digits[p[i] & 15];
    }
    out[2 * n] = 0;
}

static int nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Exactly 2n hex digits. */
static int from_hex(const char *s, size_t slen, uint8_t *out, size_t n)
{
    size_t i;
    if (slen != 2 * n) return 0;
    for (i = 0; i < n; i++) {
        int hi = nibble(s[2 * i]), lo = nibble(s[2 * i + 1]);
        if (hi < 0 || lo < 0) return 0;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return 1;
}

static int same(const uint8_t *a, const uint8_t *b, size_t n)
{
    unsigned diff = 0;
    size_t i;
    for (i = 0; i < n; i++) diff |= (unsigned)(a[i] ^ b[i]);
    return diff == 0;
}

/* The value of query parameter name in [q, q + qlen), or NULL. */
static const char *param(const char *q, size_t qlen, const char *name, size_t *vlen)
{
    size_t nl = strlen(name), i = 0;
    while (i < qlen) {
        size_t end = i;
        while (end < qlen && q[end] != '&') end++;
        if (end - i > nl && !memcmp(q + i, name, nl) && q[i + nl] == '=') {
            *vlen = end - i - nl - 1;
            return q + i + nl + 1;
        }
        i = end + 1;
    }
    return NULL;
}

typedef struct {
    char *out;
    size_t max, len;
    int overflow;
} buf_t;

static void put(buf_t *b, const char *fmt, ...)
{
    va_list ap;
    int r;
    if (b->overflow) return;
    va_start(ap, fmt);
    r = vsnprintf(b->out + b->len, b->max - b->len, fmt, ap);
    va_end(ap);
    if (r < 0 || (size_t)r >= b->max - b->len) b->overflow = 1;
    else b->len += (size_t)r;
}

static size_t respond(char *out, size_t max, int code, const char *type, const char *body, size_t body_len)
{
    const char *reason = code == 200 ? "OK" : code == 400 ? "Bad Request" : code == 401 ? "Unauthorized" :
                         code == 403 ? "Forbidden" : code == 404 ? "Not Found" : code == 405 ? "Method Not Allowed" :
                         code == 429 ? "Too Many Requests" : "Service Unavailable";
    int r = snprintf(out, max,
                     "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\nCache-Control: no-store\r\n"
                     "X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
                     "Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; "
                     "style-src 'unsafe-inline'; connect-src 'self'\r\nConnection: close\r\n\r\n",
                     code, reason, type, (unsigned)body_len);
    if (r < 0 || (size_t)r + body_len > max) return 0;
    memcpy(out + r, body, body_len);
    return (size_t)r + body_len;
}

static size_t json(char *out, size_t max, int code, const char *body)
{
    return respond(out, max, code, "application/json", body, strlen(body));
}

static void host_log(const pvd_host_t *host, const char *line)
{
    if (host->log) host->log(host->ctx, line);
}

/* ---------------- nonces and tokens ---------------- */

static void expire(pvd_http_t *h, uint64_t now)
{
    int i;
    for (i = 0; i < PVD_HTTP_NONCES; i++)
        if (h->nonce_used[i] && (now < h->nonce_at[i] || now - h->nonce_at[i] > NONCE_LIFE_MS)) h->nonce_used[i] = 0;
    for (i = 0; i < PVD_HTTP_TOKENS; i++)
        if (h->token_used[i] && (now < h->token_seen[i] || now - h->token_seen[i] > TOKEN_IDLE_MS)) h->token_used[i] = 0;
}

/* Slot of a live nonce given as hex, or -1. */
static int find_nonce(pvd_http_t *h, const char *s, size_t n)
{
    uint8_t v[PVD_NONCE];
    int i;
    if (!s || !from_hex(s, n, v, PVD_NONCE)) return -1;
    for (i = 0; i < PVD_HTTP_NONCES; i++)
        if (h->nonce_used[i] && same(h->nonce[i], v, PVD_NONCE)) return i;
    return -1;
}

static int find_token(pvd_http_t *h, const char *s, size_t n, uint64_t now)
{
    uint8_t v[PVD_NONCE];
    int i;
    if (!s || !from_hex(s, n, v, PVD_NONCE)) return -1;
    for (i = 0; i < PVD_HTTP_TOKENS; i++)
        if (h->token_used[i] && same(h->token[i], v, PVD_NONCE)) {
            h->token_seen[i] = now;
            return i;
        }
    return -1;
}

/* ---------------- endpoints ---------------- */

static size_t api_hello(pvd_http_t *h, const pvd_host_t *host, uint64_t now, char *out, size_t max)
{
    uint8_t key[PVD_KEY], id[32];
    char nonce[2 * PVD_NONCE + 1], key_id[2 * PVD_KEY_ID + 1], body[256];
    int i, slot = 0, have_key;
    uint64_t oldest = ~(uint64_t)0;
    for (i = 0; i < PVD_HTTP_NONCES; i++) {
        if (!h->nonce_used[i]) { slot = i; break; }
        if (h->nonce_at[i] < oldest) { oldest = h->nonce_at[i]; slot = i; }
    }
    if (host->random(host->ctx, h->nonce[slot], PVD_NONCE) != 0) return json(out, max, 503, "{\"error\":\"random\"}");
    h->nonce_used[slot] = 1;
    h->nonce_at[slot] = now;
    to_hex(h->nonce[slot], PVD_NONCE, nonce);
    have_key = host->key(host->ctx, key) == 0;
    key_id[0] = 0;
    if (have_key) {
        pvd_sha256(key, PVD_KEY, id);
        to_hex(id, PVD_KEY_ID, key_id);
    }
    memset(key, 0, sizeof(key));
    snprintf(body, sizeof(body),
             "{\"version\":%u,\"nonce\":\"%s\",\"pairing_open\":%s,\"key_id\":\"%s\",\"catalog_count\":%u,"
             "\"catalog_hash\":\"%08x\"}",
             PVD_VERSION, nonce, host->pairing_open(host->ctx) ? "true" : "false", key_id, pvd_catalog_count,
             (unsigned)pvd_catalog_hash());
    return json(out, max, 200, body);
}

static size_t api_pair(pvd_http_t *h, const pvd_host_t *host, const char *q, size_t qn, char *out, size_t max)
{
    uint8_t key[PVD_KEY];
    char hexkey[2 * PVD_KEY + 1], body[128];
    size_t n = 0;
    const char *c = param(q, qn, "c", &n);
    if (find_nonce(h, c, n) < 0) return json(out, max, 400, "{\"error\":\"nonce\"}");
    if (!host->pairing_open(host->ctx) || host->key(host->ctx, key) != 0) {
        host_log(host, "web pairing refused (closed)");
        return json(out, max, 403, "{\"error\":\"pairing closed\"}");
    }
    to_hex(key, PVD_KEY, hexkey);
    memset(key, 0, sizeof(key));
    snprintf(body, sizeof(body), "{\"key\":\"%s\"}", hexkey);
    memset(hexkey, 0, sizeof(hexkey));
    host->paired(host->ctx);
    host_log(host, "paired a browser over Wi-Fi");
    n = json(out, max, 200, body);
    memset(body, 0, sizeof(body));
    return n;
}

static size_t api_auth(pvd_http_t *h, const pvd_host_t *host, uint64_t now, const char *q, size_t qn, char *out,
                       size_t max)
{
    uint8_t key[PVD_KEY], msg[4 + 2 * PVD_NONCE], mac[32], given[32];
    char tok[2 * PVD_NONCE + 1], body[96];
    size_t cn = 0, an = 0, mn = 0;
    const char *c = param(q, qn, "c", &cn), *a = param(q, qn, "a", &an), *m = param(q, qn, "m", &mn);
    int slot, i, ok;
    if (now < h->locked_until) return json(out, max, 429, "{\"error\":\"locked\"}");
    slot = find_nonce(h, c, cn);
    if (slot < 0 || !a || !m || !from_hex(a, an, msg + 4, PVD_NONCE) || !from_hex(m, mn, given, 32))
        return json(out, max, 400, "{\"error\":\"request\"}");
    memcpy(msg, "PVD1", 4);
    memcpy(msg + 4 + PVD_NONCE, h->nonce[slot], PVD_NONCE);
    h->nonce_used[slot] = 0;                         /* one attempt per nonce */
    if (host->key(host->ctx, key) != 0) return json(out, max, 403, "{\"error\":\"not paired\"}");
    pvd_hmac_sha256(key, PVD_KEY, msg, sizeof(msg), mac);
    memset(key, 0, sizeof(key));
    ok = same(mac, given, 32);
    if (!ok) {
        if (now < h->failure_window || now - h->failure_window > AUTH_LOCK_MS) {
            h->failure_window = now;
            h->failures = 0;
        }
        if (++h->failures >= AUTH_FAILURES_MAX) {
            h->locked_until = now + AUTH_LOCK_MS;
            h->failures = 0;
            host_log(host, "web authentication locked for 60 s");
        } else {
            host_log(host, "web authentication failed");
        }
        return json(out, max, 401, "{\"error\":\"authentication\"}");
    }
    slot = 0;
    for (i = 0; i < PVD_HTTP_TOKENS; i++) {
        if (!h->token_used[i]) { slot = i; break; }
        if (h->token_seen[i] < h->token_seen[slot]) slot = i;
    }
    if (host->random(host->ctx, h->token[slot], PVD_NONCE) != 0) return json(out, max, 503, "{\"error\":\"random\"}");
    h->token_used[slot] = 1;
    h->token_seen[slot] = now;
    to_hex(h->token[slot], PVD_NONCE, tok);
    snprintf(body, sizeof(body), "{\"token\":\"%s\"}", tok);
    host_log(host, "web session authenticated");
    return json(out, max, 200, body);
}

static size_t api_catalog(char *out, size_t max)
{
    static char body[PVD_HTTP_RESPONSE_MAX - 512];
    buf_t b = { body, sizeof(body), 0, 0 };
    unsigned i;
    put(&b, "{\"hash\":\"%08x\",\"signals\":[", (unsigned)pvd_catalog_hash());
    for (i = 0; i < pvd_catalog_count; i++)
        put(&b, "%s{\"i\":%u,\"path\":\"%s\",\"unit\":\"%s\"}", i ? "," : "", i, pvd_catalog[i].path,
            pvd_catalog[i].unit);
    put(&b, "]}");
    if (b.overflow) return json(out, max, 503, "{\"error\":\"size\"}");
    return respond(out, max, 200, "application/json", body, b.len);
}

static size_t api_data(const pvd_snapshot_t *snap, int stale, char *out, size_t max)
{
    char body[64 + 32 * PVD_MAX_SIGNALS];
    buf_t b = { body, sizeof(body), 0, 0 };
    unsigned i, n = 0;
    put(&b, "{\"seq\":%u,\"stale\":%s,\"v\":[", snap ? (unsigned)snap->seq : 0u, !snap || stale ? "true" : "false");
    for (i = 0; snap && !stale && i < snap->count && i < pvd_catalog_count && i < PVD_MAX_SIGNALS; i++) {
        float v = snap->value[i];
        if (!(snap->valid & ((uint64_t)1 << i)) || v != v || v > 3.0e38f || v < -3.0e38f) continue;
        put(&b, "%s[%u,%.6g]", n++ ? "," : "", i, (double)v);
    }
    put(&b, "]}");
    if (b.overflow) return json(out, max, 503, "{\"error\":\"size\"}");
    return respond(out, max, 200, "application/json", body, b.len);
}

size_t pvd_http_handle(pvd_http_t *h, const pvd_host_t *host, const pvd_snapshot_t *snap, int stale,
                       uint64_t now_ms, const char *req, size_t len, char *out, size_t out_max)
{
    const char *path, *q = NULL, *end;
    size_t plen, qn = 0, tn = 0;
    const char *t;
    expire(h, now_ms);
    if (len < 5 || memcmp(req, "GET ", 4) != 0) return json(out, out_max, 405, "{\"error\":\"GET only\"}");
    path = req + 4;
    end = memchr(path, ' ', len - 4);
    if (!end) return json(out, out_max, 400, "{\"error\":\"request\"}");
    plen = (size_t)(end - path);
    {
        const char *mark = memchr(path, '?', plen);
        if (mark) {
            q = mark + 1;
            qn = (size_t)(end - q);
            plen = (size_t)(mark - path);
        }
    }
#define IS(p) (plen == sizeof(p) - 1 && !memcmp(path, p, plen))
    if (IS("/") || IS("/index.html"))
        return respond(out, out_max, 200, "text/html; charset=utf-8", pvd_dashboard_html,
                       sizeof(pvd_dashboard_html) - 1);
    if (IS("/api/hello")) return api_hello(h, host, now_ms, out, out_max);
    if (IS("/api/pair")) return api_pair(h, host, q, qn, out, out_max);
    if (IS("/api/auth")) return api_auth(h, host, now_ms, q, qn, out, out_max);
    if (IS("/api/catalog") || IS("/api/data")) {
        t = q ? param(q, qn, "t", &tn) : NULL;
        if (find_token(h, t, tn, now_ms) < 0) return json(out, out_max, 401, "{\"error\":\"token\"}");
        return IS("/api/catalog") ? api_catalog(out, out_max) : api_data(snap, stale, out, out_max);
    }
#undef IS
    return json(out, out_max, 404, "{\"error\":\"not found\"}");
}
