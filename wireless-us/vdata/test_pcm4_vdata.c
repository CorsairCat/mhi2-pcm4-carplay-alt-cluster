/* Host test for pcm4_vdata.c: cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=address,undefined
 *   test_pcm4_vdata.c pcm4_vdata.c -o test && ./test */
#include "pcm4_vdata.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void hex(const uint8_t *p, size_t n, char *out)
{
    size_t i;
    for (i = 0; i < n; i++) snprintf(out + 2 * i, 3, "%02x", p[i]);
}

/* ---------------- fake host ---------------- */

typedef struct {
    uint8_t out[16384];
    size_t out_len;
    int have_key, pairing, paired_calls, fail_send;
    uint8_t key[PVD_KEY];
    uint8_t next_random;
} fake_t;

static int f_send(void *ctx, const uint8_t *frame, size_t len)
{
    fake_t *f = (fake_t *)ctx;
    if (f->fail_send) return -1;
    assert(f->out_len + len <= sizeof(f->out));
    memcpy(f->out + f->out_len, frame, len);
    f->out_len += len;
    return 0;
}
static int f_random(void *ctx, uint8_t *out, size_t n)
{
    fake_t *f = (fake_t *)ctx;
    size_t i;
    for (i = 0; i < n; i++) out[i] = f->next_random++;
    return 0;
}
static int f_key(void *ctx, uint8_t out[PVD_KEY])
{
    fake_t *f = (fake_t *)ctx;
    if (!f->have_key) return -1;
    memcpy(out, f->key, PVD_KEY);
    return 0;
}
static int f_pairing(void *ctx) { return ((fake_t *)ctx)->pairing; }
static void f_paired(void *ctx) { ((fake_t *)ctx)->paired_calls++; }
static void f_log(void *ctx, const char *line) { (void)ctx; (void)line; }

static void session(pvd_session_t *s, fake_t *f, int wired)
{
    pvd_host_t h = { f, f_send, f_random, f_key, f_pairing, f_paired, f_log };
    pvd_session_init(s, &h, wired);
}

/* Pop the next frame the car sent: returns type, payload in *p, length in *n. */
static int pop(fake_t *f, size_t *off, const uint8_t **p, size_t *n)
{
    const uint8_t *fr;
    if (*off + PVD_FRAME_HEADER > f->out_len) return -1;
    fr = f->out + *off;
    assert(fr[0] == 'P' && fr[1] == 'V' && fr[2] == 1);
    *n = (size_t)(fr[4] | fr[5] << 8);
    *p = fr + PVD_FRAME_HEADER;
    *off += PVD_FRAME_HEADER + *n;
    assert(*off <= f->out_len);
    return fr[3];
}

static int feed(pvd_session_t *s, uint8_t type, const uint8_t *payload, size_t len, int split)
{
    uint8_t fr[PVD_FRAME_HEADER + PVD_MAX_PAYLOAD];
    size_t n = pvd_frame(fr, sizeof(fr), type, payload, len), i;
    if (!split) return pvd_session_feed(s, fr, n);
    for (i = 0; i < n; i++)
        if (pvd_session_feed(s, fr + i, 1) != 0) return -1;   /* byte by byte */
    return 0;
}

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void test_sha(void)
{
    uint8_t d[32], key[131];
    char h[65];
    static const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    pvd_sha256("abc", 3, d);
    hex(d, 32, h);
    assert(!strcmp(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    pvd_sha256("", 0, d);
    hex(d, 32, h);
    assert(!strcmp(h, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    pvd_sha256(two, strlen(two), d);
    hex(d, 32, h);
    assert(!strcmp(h, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    /* RFC 4231 cases 1, 2 and 6 (key longer than a block). */
    memset(key, 0x0b, 20);
    pvd_hmac_sha256(key, 20, "Hi There", 8, d);
    hex(d, 32, h);
    assert(!strcmp(h, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));
    pvd_hmac_sha256((const uint8_t *)"Jefe", 4, "what do ya want for nothing?", 28, d);
    hex(d, 32, h);
    assert(!strcmp(h, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
    memset(key, 0xaa, 131);
    pvd_hmac_sha256(key, 131, "Test Using Larger Than Block-Size Key - Hash Key First", 54, d);
    hex(d, 32, h);
    assert(!strcmp(h, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
}

static size_t make_snapshot(uint8_t *b, unsigned count, uint64_t valid, uint32_t seq, const float *v)
{
    unsigned i;
    memset(b, 0, PVD2_HEADER + 4u * count);
    memcpy(b, "PVD2", 4);
    b[4] = 1;
    b[5] = (uint8_t)count;
    memcpy(b + 8, &seq, 4);
    b[12] = 0x10; b[13] = 0x27;                       /* ms = 10000 */
    for (i = 0; i < 4; i++) b[16 + i] = (uint8_t)(valid >> (8 * i));
    for (i = 0; i < 4; i++) b[20 + i] = (uint8_t)(valid >> (32 + 8 * i));
    for (i = 0; i < count; i++) memcpy(b + PVD2_HEADER + 4 * i, &v[i], 4);
    return PVD2_HEADER + 4u * count;
}

static void test_snapshot(void)
{
    uint8_t b[PVD2_HEADER + 4 * 64];
    float v[64];
    pvd_snapshot_t s;
    size_t n;
    unsigned i;
    for (i = 0; i < 64; i++) v[i] = (float)i + 0.5f;
    v[5] = NAN;
    n = make_snapshot(b, 51, 0xffffffffffffffffULL, 7, v);
    assert(pvd_parse_snapshot(b, n, &s) && s.count == 51 && s.seq == 7 && s.ms == 10000);
    assert(s.valid == (((uint64_t)1 << 51) - 1 & ~((uint64_t)1 << 5)));       /* NaN and extra bits dropped */
    assert(s.value[50] == 50.5f);
    assert(!pvd_parse_snapshot(b, n - 1, &s));
    b[3] = '1';
    assert(!pvd_parse_snapshot(b, n, &s));
    assert(pvd_catalog_count == 51);
    assert(!strcmp(pvd_catalog[PVD_YAW].path, "Vehicle.AngularVelocity.Yaw"));
    assert(!strcmp(pvd_catalog[50].path, "Vehicle.Private.PCM4.FuelWarning"));
    assert(!strcmp(pvd_catalog[PVD_STEERING].path, "Vehicle.Chassis.SteeringWheel.Angle"));
}

static void hello(pvd_session_t *s, uint8_t nonce_base, int split)
{
    uint8_t p[1 + PVD_NONCE + 8];
    unsigned i;
    p[0] = 1;
    for (i = 0; i < PVD_NONCE; i++) p[1 + i] = (uint8_t)(nonce_base + i);
    memcpy(p + 1 + PVD_NONCE, "testapp\0", 8);
    assert(feed(s, PVD_HELLO, p, sizeof(p), split) == 0);
}

static void test_session(void)
{
    fake_t f;
    pvd_session_t s;
    size_t off = 0, n;
    const uint8_t *p;
    uint8_t mac[32], msg[4 + 32], sub[9], app_nonce[16], car_nonce[16], key_id[32];
    pvd_snapshot_t snap;
    unsigned i;

    memset(&f, 0, sizeof(f));
    f.have_key = 1;
    f.pairing = 1;
    for (i = 0; i < PVD_KEY; i++) f.key[i] = (uint8_t)(0xa0 + i);
    f.next_random = 0x40;

    /* First app over Wi-Fi: hello, pairing (open), catalog, subscribe, data. */
    session(&s, &f, 0);
    assert(feed(&s, PVD_CATALOG_REQUEST, NULL, 0, 0) == -1);         /* hello first */
    session(&s, &f, 0);
    f.out_len = 0;
    hello(&s, 0x10, 1);
    assert(pop(&f, &off, &p, &n) == PVD_HELLO_ACK && n == 1 + 16 + 8 + 2 + 4 + 1);
    assert(p[0] == 1 && p[1] == 0x40 && p[16] == 0x4f);
    pvd_sha256(f.key, 32, key_id);
    assert(!memcmp(p + 17, key_id, 8));
    assert((p[25] | p[26] << 8) == 51 && rd32(p + 27) == pvd_catalog_hash());
    assert(p[31] == (PVD_FLAG_PAIRING_OPEN | PVD_FLAG_PAIRED));
    assert(feed(&s, PVD_CATALOG_REQUEST, NULL, 0, 0) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_ERROR && p[0] == PVD_ERR_NOT_AUTHENTICATED);
    assert(feed(&s, PVD_PAIR_REQUEST, NULL, 0, 0) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_PAIR && n == 40 && !memcmp(p, f.key, 32) && !memcmp(p + 32, key_id, 8));
    assert(f.paired_calls == 1 && s.phase == PVD_S_READY);
    assert(feed(&s, PVD_CATALOG_REQUEST, NULL, 0, 1) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_CATALOG && (p[0] | p[1] << 8) == 51);
    {
        /* walk the catalog */
        size_t o = 6;
        for (i = 0; i < 51; i++) {
            assert((unsigned)(p[o] | p[o + 1] << 8) == i && p[o + 2] == 1);
            o += 4 + p[o + 3];
            assert(p[o] == strlen(pvd_catalog[i].path) && !memcmp(p + o + 1, pvd_catalog[i].path, p[o]));
            o += 1 + p[o];
        }
        assert(o == n);
    }
    /* speed at 5 Hz, outside temperature on change, unknown id ignored */
    sub[0] = 0; sub[1] = 0; sub[2] = 5;
    sub[3] = 37; sub[4] = 0; sub[5] = 0;
    sub[6] = 200; sub[7] = 0; sub[8] = 1;
    assert(feed(&s, PVD_SUBSCRIBE, sub, 9, 0) == 0 && off == f.out_len);
    memset(&snap, 0, sizeof(snap));
    snap.count = 51;
    snap.ms = 1234;
    snap.valid = 1u | (uint64_t)1 << 37;
    snap.value[0] = 88.5f;
    snap.value[37] = -4.5f;
    assert(pvd_session_tick(&s, &snap, 1000) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_DATA && n == 4 + 6 + 6 && rd32(p) == 1234);
    assert(p[4] == 0 && p[10] == 37);
    assert(pvd_session_tick(&s, &snap, 1100) == 0 && off == f.out_len);    /* not due, unchanged */
    assert(pvd_session_tick(&s, &snap, 1200) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_DATA && n == 4 + 6 && p[4] == 0);      /* only speed */
    snap.valid = 1;                                                             /* temperature invalid */
    assert(pvd_session_tick(&s, &snap, 1250) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_DATA && n == 4 + 2 && (p[4] | p[5] << 8) == (37 | PVD_INVALID_BIT));
    assert(pvd_session_tick(&s, &snap, 1300) == 0 && off == f.out_len);
    /* ping */
    assert(feed(&s, PVD_PING, (const uint8_t *)"xy", 2, 0) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_PONG && n == 2 && p[0] == 'x');
    assert(feed(&s, PVD_PAIR_REQUEST, NULL, 0, 0) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_ERROR && p[0] == PVD_ERR_SEQUENCE);

    /* Second session: pairing closed, HMAC authentication. */
    f.pairing = 0;
    f.out_len = 0;
    off = 0;
    session(&s, &f, 0);
    hello(&s, 0x20, 0);
    assert(pop(&f, &off, &p, &n) == PVD_HELLO_ACK && p[31] == PVD_FLAG_PAIRED);
    memcpy(car_nonce, p + 1, 16);
    for (i = 0; i < 16; i++) app_nonce[i] = (uint8_t)(0x20 + i);
    assert(feed(&s, PVD_PAIR_REQUEST, NULL, 0, 0) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_ERROR && p[0] == PVD_ERR_PAIRING_CLOSED && f.paired_calls == 1);
    memcpy(msg, "PVD1", 4);
    memcpy(msg + 4, app_nonce, 16);
    memcpy(msg + 20, car_nonce, 16);
    pvd_hmac_sha256(f.key, 32, msg, sizeof(msg), mac);
    mac[0] ^= 1;
    assert(feed(&s, PVD_AUTH, mac, 32, 0) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_AUTH_RESULT && p[0] == 1 && s.phase == PVD_S_AUTH);
    mac[0] ^= 1;
    assert(feed(&s, PVD_AUTH, mac, 32, 0) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_AUTH_RESULT && p[0] == 0 && s.phase == PVD_S_READY);

    /* Third session: three wrong MACs close it. */
    session(&s, &f, 0);
    f.out_len = 0;
    off = 0;
    hello(&s, 0x30, 0);
    memset(mac, 0, 32);
    assert(feed(&s, PVD_AUTH, mac, 32, 0) == 0);
    assert(feed(&s, PVD_AUTH, mac, 32, 0) == 0);
    assert(feed(&s, PVD_AUTH, mac, 32, 0) == -1 && s.phase == PVD_S_CLOSED);
    assert(pvd_session_feed(&s, mac, 1) == -1);

    /* Cable: the pairing flag says wired; no key at all -> AUTH result 2. */
    f.have_key = 0;
    f.pairing = 1;
    session(&s, &f, 1);
    f.out_len = 0;
    off = 0;
    hello(&s, 0x40, 0);
    assert(pop(&f, &off, &p, &n) == PVD_HELLO_ACK && p[31] == (PVD_FLAG_PAIRING_OPEN | PVD_FLAG_WIRED));
    assert(feed(&s, PVD_AUTH, mac, 32, 0) == 0);
    assert(pop(&f, &off, &p, &n) == PVD_AUTH_RESULT && p[0] == 2);

    /* Bad frames close the session. */
    session(&s, &f, 0);
    assert(pvd_session_feed(&s, (const uint8_t *)"XV\1\1\0\0", 6) == -1);
    session(&s, &f, 0);
    assert(pvd_session_feed(&s, (const uint8_t *)"PV\2\1\0\0", 6) == -1);
    session(&s, &f, 0);
    assert(pvd_session_feed(&s, (const uint8_t *)"PV\1\1\xff\xff", 6) == -1);
    session(&s, &f, 0);
    {
        uint8_t v2[2] = { 2, 0 };
        assert(feed(&s, PVD_HELLO, v2, 2, 0) == -1);                  /* short hello */
    }

    /* Random garbage never crashes. */
    srand(7);
    for (i = 0; i < 20000; i++) {
        uint8_t junk[64];
        unsigned j, len = (unsigned)(rand() % 64);
        f.have_key = rand() & 1;
        f.pairing = rand() & 1;
        if (i % 50 == 0) session(&s, &f, rand() & 1);
        for (j = 0; j < len; j++) junk[j] = (uint8_t)rand();
        if (len >= 2 && (rand() & 1)) { junk[0] = 'P'; junk[1] = 'V'; if (len > 2) junk[2] = 1; }
        f.out_len = 0;
        (void)pvd_session_feed(&s, junk, len);
        (void)pvd_session_tick(&s, &snap, i);
    }
}

static int checksum_ok(const char *s)
{
    const char *star = strchr(s, '*');
    uint8_t ck = 0;
    const char *q;
    unsigned want;
    if (s[0] != '$' || !star) return 0;
    for (q = s + 1; q < star; q++) ck ^= (uint8_t)*q;
    return sscanf(star + 1, "%2X", &want) == 1 && want == ck && strlen(star) == 3;
}

static void test_motion(void)
{
    pvd_motion_sample_t a[3], g[3];
    pvd_motion_map_t m;
    pvd_snapshot_t snap;
    char s[400];
    size_t n;

    memset(&snap, 0, sizeof(snap));
    snap.count = 51;
    snap.valid = 0xf;
    snap.value[PVD_SPEED] = 50.0f;
    snap.value[PVD_ACC_LONG] = 1.96133f;                 /* 0.2 g */
    snap.value[PVD_ACC_LAT] = -4.903325f;                /* -0.5 g */
    snap.value[PVD_YAW] = 12.5f;
    assert(pvd_motion_map_parse(NULL, NULL, NULL, &m) && m.sign_long == 1 && m.yaw_scale == 1.0);
    assert(pvd_motion_from_snapshot(&snap, &m, 3723456, &a[0], &g[0]));
    assert(fabsf(a[0].x - 0.2f) < 1e-4f && fabsf(a[0].y + 0.5f) < 1e-4f && a[0].z == 1.0f);
    assert(g[0].x == 0.0f && g[0].z == 12.5f);
    assert(pvd_motion_map_parse("+-+", "rad", "g", &m) && m.sign_lat == -1 && m.acc_scale > 9.8);
    snap.value[PVD_ACC_LAT] = -0.5f;                     /* g */
    snap.value[PVD_YAW] = 0.1f;                          /* rad/s */
    assert(pvd_motion_from_snapshot(&snap, &m, 3723556, &a[1], &g[1]));
    assert(fabsf(a[1].y - 0.5f) < 1e-4f && fabsf(g[1].z - 5.729578f) < 1e-3f);
    assert(!pvd_motion_map_parse("++", NULL, NULL, &m) && !pvd_motion_map_parse("+x+", NULL, NULL, &m));
    assert(!pvd_motion_map_parse("+++", "grad", NULL, &m));
    assert(pvd_motion_map_parse("+++", "deg", "ms2", &m));
    snap.value[PVD_YAW] = 500.0f;                        /* implausible */
    assert(!pvd_motion_from_snapshot(&snap, &m, 1, &a[2], &g[2]));
    snap.value[PVD_YAW] = 1.0f;
    snap.valid = 0x7;                                    /* yaw invalid */
    assert(!pvd_motion_from_snapshot(&snap, &m, 1, &a[2], &g[2]));

    a[1].t_ms = 3723556;
    a[2] = a[1];
    a[2].t_ms = 3723656;
    g[1].t_ms = 3723556;
    g[2] = g[1];
    g[2].t_ms = 3723656;
    n = pvd_format_paacd(s, sizeof(s), a, 3);
    assert(n == strlen(s) && checksum_ok(s));
    assert(!strncmp(s, "$PAACD,3723.456,9.80665,3,0.00,0.2000,-0.5000,1.0000,0.10,1.9613,0.5000,1.0000,0.20,", 84));
    n = pvd_format_pagcd(s, sizeof(s), g, 3);
    assert(n == strlen(s) && checksum_ok(s));
    assert(!strncmp(s, "$PAGCD,3723.456,3,0.00,0.000,0.000,12.500,0.10,0.000,0.000,5.730,0.20,", 70));
    assert(pvd_format_paacd(s, 20, a, 3) == 0 && pvd_format_pagcd(s, sizeof(s), g, 0) == 0);
    assert(pvd_format_pagcd(s, sizeof(s), g, PVD_MOTION_MAX_SAMPLES + 1) == 0);
    {
        /* Widest values the plausibility gate lets through still fit PVD_MOTION_SENTENCE_MAX. */
        pvd_motion_sample_t w[PVD_MOTION_MAX_SAMPLES];
        char big[PVD_MOTION_SENTENCE_MAX];
        unsigned k;
        for (k = 0; k < PVD_MOTION_MAX_SAMPLES; k++) {
            w[k].t_ms = 86399000u + 999u * k;
            w[k].x = -2.9999f; w[k].y = -2.9999f; w[k].z = -179.999f;
        }
        assert(pvd_format_paacd(big, sizeof(big), w, PVD_MOTION_MAX_SAMPLES) > 0);
        assert(pvd_format_pagcd(big, sizeof(big), w, PVD_MOTION_MAX_SAMPLES) > 0);
    }
}

int main(void)
{
    test_sha();
    test_snapshot();
    test_session();
    test_motion();
    puts("pcm4_vdata: SHA-256/HMAC vectors, PVD2 parse, pairing/auth/catalog/subscribe/data, "
         "error paths, 20000 random frames, PAACD/PAGCD ok");
    return 0;
}
