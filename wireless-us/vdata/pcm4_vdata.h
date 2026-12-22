/*
 * PCM4 Vehicle Data (PVD) - shared, host-testable core (docs/VEHICLE_DATA_PROTOCOL.md).
 *
 *  - PVD2 snapshot file written by the HMI add-on (local.pcm4.Pcm4acVehicleData)
 *  - the signal catalog (index = PVD2 slot = protocol signal id)
 *  - SHA-256 / HMAC-SHA256
 *  - one protocol session (framing, pairing, authentication, catalog,
 *    subscriptions, data), independent of the transport
 *  - the Apple vehicle motion sentences $PAACD / $PAGCD (iAP2 LocationInformation)
 */
#ifndef PCM4_VDATA_H
#define PCM4_VDATA_H

#include <stddef.h>
#include <stdint.h>

/* ---------------- PVD2 snapshot ---------------- */

#define PVD2_MAGIC "PVD2"
#define PVD2_HEADER 24u
#define PVD2_DEFAULT_FILE "/tmp/pcm4-vdata.bin"
#define PVD_MAX_SIGNALS 64u

typedef struct {
    uint32_t seq;
    uint32_t ms;                 /* HMI wall clock, low 32 bits */
    uint64_t valid;              /* bit i: signal i valid */
    uint8_t count;
    float value[PVD_MAX_SIGNALS];
} pvd_snapshot_t;

/* 1 on a well-formed PVD2 buffer (count may exceed the catalog; extra slots are kept). */
int pvd_parse_snapshot(const uint8_t *buf, size_t len, pvd_snapshot_t *out);

/* ---------------- catalog ---------------- */

enum {
    PVD_SPEED = 0, PVD_ACC_LONG = 1, PVD_ACC_LAT = 2, PVD_YAW = 3,
    PVD_STEERING = 11, PVD_REVERSE = 44, PVD_STANDSTILL = 49
};

typedef struct {
    const char *path;            /* COVESA VSS, or Vehicle.Private.PCM4.* */
    const char *unit;            /* VSS unit name, "raw" when DSI does not say */
} pvd_signal_t;

extern const pvd_signal_t pvd_catalog[];
extern const unsigned pvd_catalog_count;
uint32_t pvd_catalog_hash(void);   /* FNV-1a over paths and units, for app caches */

/* ---------------- SHA-256 / HMAC ---------------- */

typedef struct {
    uint32_t h[8];
    uint64_t bytes;
    uint8_t buf[64];
    size_t fill;
} pvd_sha256_t;

void pvd_sha256_init(pvd_sha256_t *c);
void pvd_sha256_update(pvd_sha256_t *c, const void *data, size_t len);
void pvd_sha256_final(pvd_sha256_t *c, uint8_t out[32]);
void pvd_sha256(const void *data, size_t len, uint8_t out[32]);
void pvd_hmac_sha256(const uint8_t *key, size_t key_len, const void *msg, size_t msg_len, uint8_t out[32]);

/* ---------------- protocol ---------------- */

#define PVD_VERSION 1u
#define PVD_FRAME_HEADER 6u
#define PVD_MAX_PAYLOAD 4096u
#define PVD_NONCE 16u
#define PVD_KEY 32u
#define PVD_KEY_ID 8u
#define PVD_MAX_RATE_HZ 10u
#define PVD_MAX_AUTH_FAILURES 3u

enum {
    PVD_HELLO = 0x01, PVD_HELLO_ACK = 0x02, PVD_AUTH = 0x03, PVD_AUTH_RESULT = 0x04,
    PVD_PAIR_REQUEST = 0x05, PVD_PAIR = 0x06,
    PVD_CATALOG_REQUEST = 0x10, PVD_CATALOG = 0x11,
    PVD_SUBSCRIBE = 0x20, PVD_DATA = 0x21,
    PVD_PING = 0x30, PVD_PONG = 0x31,
    PVD_ERROR = 0x7f
};

enum {
    PVD_ERR_FRAME = 1, PVD_ERR_NOT_AUTHENTICATED = 2, PVD_ERR_PAIRING_CLOSED = 3,
    PVD_ERR_UNKNOWN_TYPE = 4, PVD_ERR_VERSION = 5, PVD_ERR_SEQUENCE = 6
};

/* HELLO_ACK flags */
#define PVD_FLAG_PAIRING_OPEN 0x01
#define PVD_FLAG_PAIRED 0x02           /* a key exists and was handed out before */
#define PVD_FLAG_WIRED 0x04

#define PVD_INVALID_BIT 0x8000u

typedef enum { PVD_S_HELLO, PVD_S_AUTH, PVD_S_READY, PVD_S_CLOSED } pvd_phase_t;

/* What the session needs from its owner. */
typedef struct {
    void *ctx;
    /* Write one complete frame; return 0 on success. */
    int (*send)(void *ctx, const uint8_t *frame, size_t len);
    /* Fill n random bytes; return 0 on success. */
    int (*random)(void *ctx, uint8_t *out, size_t n);
    /* The pairing key; return 0 when one exists. */
    int (*key)(void *ctx, uint8_t out[PVD_KEY]);
    /* May this session receive the key now? */
    int (*pairing_open)(void *ctx);
    /* The key was handed out on this session. */
    void (*paired)(void *ctx);
    /* Log line without identifiers. */
    void (*log)(void *ctx, const char *line);
} pvd_host_t;

typedef struct {
    pvd_host_t host;
    int wired;
    pvd_phase_t phase;
    uint8_t app_nonce[PVD_NONCE];
    uint8_t car_nonce[PVD_NONCE];
    unsigned auth_failures;
    uint8_t rx[PVD_FRAME_HEADER + PVD_MAX_PAYLOAD];
    size_t rx_fill;
    uint8_t rate[PVD_MAX_SIGNALS];           /* Hz, 0 = not subscribed */
    uint8_t on_change[PVD_MAX_SIGNALS];      /* subscribed with rate 0 */
    uint64_t next_due[PVD_MAX_SIGNALS];      /* session clock, ms */
    uint64_t sent_valid;
    float sent_value[PVD_MAX_SIGNALS];
    uint64_t sent_mask;                      /* has a value been sent for signal i */
    unsigned data_frames;
} pvd_session_t;

void pvd_session_init(pvd_session_t *s, const pvd_host_t *host, int wired);
/* Feed received bytes. Returns 0, or -1 when the session must be closed. */
int pvd_session_feed(pvd_session_t *s, const uint8_t *data, size_t len);
/* Send due DATA for the snapshot at session time now_ms. Returns 0 or -1 (send failed). */
int pvd_session_tick(pvd_session_t *s, const pvd_snapshot_t *snap, uint64_t now_ms);

/* Build one frame into out (PVD_FRAME_HEADER + len bytes). */
size_t pvd_frame(uint8_t *out, size_t out_max, uint8_t type, const uint8_t *payload, size_t len);

/* ---------------- Apple vehicle motion sentences ---------------- */

typedef struct {
    uint64_t t_ms;               /* monotonic */
    float x, y, z;               /* PAACD: g; PAGCD: degrees/second */
} pvd_motion_sample_t;

#define PVD_MOTION_MAX_SAMPLES 10u
#define PVD_MOTION_SENTENCE_MAX 420u     /* 10 samples of the widest plausible values + "*CS" */
#define PVD_STANDARD_GRAVITY 9.80665

/* $PAACD,<ref s>,<g m/s^2>,<n>,{<dt s>,<x>,<y>,<z>}*CS ; returns strlen, 0 on overflow. */
size_t pvd_format_paacd(char *out, size_t out_max, const pvd_motion_sample_t *s, size_t n);
/* $PAGCD,<ref s>,<n>,{<dt s>,<x>,<y>,<z>}*CS */
size_t pvd_format_pagcd(char *out, size_t out_max, const pvd_motion_sample_t *s, size_t n);

/*
 * Vehicle frame (ISO 8855, as assumed for Apple's sentences): x forward, y left, z up.
 * signs: three characters for longitudinal, lateral, yaw, each '+' or '-', applied to the
 * DSI values; yaw_scale converts the DSI yaw unit to degrees/second (1 or 57.29578).
 * Returns 1 when speed, both accelerations and yaw are valid in the snapshot.
 */
typedef struct {
    int sign_long, sign_lat, sign_yaw;
    double yaw_scale;
    double acc_scale;            /* DSI acceleration unit to m/s^2 (1, or 9.80665 for g) */
} pvd_motion_map_t;

int pvd_motion_map_parse(const char *signs, const char *yaw_unit, const char *acc_unit, pvd_motion_map_t *out);
int pvd_motion_from_snapshot(const pvd_snapshot_t *snap, const pvd_motion_map_t *map, uint64_t t_ms,
                             pvd_motion_sample_t *acc, pvd_motion_sample_t *gyro);

#endif
