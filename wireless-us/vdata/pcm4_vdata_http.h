/*
 * pcm4-vdata web dashboard (A21): GET / on the data port returns one static page; the page
 * reads live values through a small JSON API that needs the same pairing key and HMAC as
 * the binary protocol (docs/VEHICLE_DATA_PROTOCOL.md, "Web dashboard"):
 *
 *   GET /api/hello                 {"nonce": car nonce, "pairing_open", "key_id", ...}
 *   GET /api/pair?c=NONCE          {"key"} only while pairing is open (Wi-Fi rules)
 *   GET /api/auth?c=NONCE&a=APP&m=HMAC-SHA256(key, "PVD1" || APP || NONCE)  {"token"}
 *   GET /api/catalog?t=TOKEN       signal paths and units
 *   GET /api/data?t=TOKEN          current valid values
 *
 * Nothing but the page and /api/hello is served without a token. Car nonces live 30 s and
 * are used once; at most 4 tokens, dropped after 60 s without use; 5 failed
 * authentications lock /api/auth for 60 s. Host-testable: no sockets here.
 */
#ifndef PCM4_VDATA_HTTP_H
#define PCM4_VDATA_HTTP_H

#include "pcm4_vdata.h"

#define PVD_HTTP_NONCES 8
#define PVD_HTTP_TOKENS 4
#define PVD_HTTP_REQUEST_MAX 2048u
#define PVD_HTTP_RESPONSE_MAX 24576u

typedef struct {
    uint8_t nonce[PVD_HTTP_NONCES][PVD_NONCE];
    uint64_t nonce_at[PVD_HTTP_NONCES];
    uint8_t nonce_used[PVD_HTTP_NONCES];     /* 1 = slot holds a live nonce */
    uint8_t token[PVD_HTTP_TOKENS][PVD_NONCE];
    uint64_t token_seen[PVD_HTTP_TOKENS];
    uint8_t token_used[PVD_HTTP_TOKENS];
    unsigned failures;
    uint64_t failure_window, locked_until;
} pvd_http_t;

/* 1 when buf starts like an HTTP request rather than a PVD frame ("GET "). */
int pvd_http_detect(const uint8_t *buf, size_t len);

/* 1 once the request head (up to the blank line) is complete. */
int pvd_http_complete(const char *req, size_t len);

/* One complete request -> a full HTTP/1.0 response in out (Connection: close).
 * host: the connection's session host (Wi-Fi pairing rules); snap: current values or NULL;
 * stale: the HMI stopped writing. Returns the response length (0 only if out is too small). */
size_t pvd_http_handle(pvd_http_t *h, const pvd_host_t *host, const pvd_snapshot_t *snap, int stale,
                       uint64_t now_ms, const char *req, size_t len, char *out, size_t out_max);

#endif /* PCM4_VDATA_HTTP_H */
