/*
 * PCM4 Vehicle Data (PVD) core - see pcm4_vdata.h and docs/VEHICLE_DATA_PROTOCOL.md.
 * No I/O here: the server (pcm4_vdata_main.c), the wireless hook and the wired helper
 * call into it, and the host test covers it.
 */
#include "pcm4_vdata.h"

#include <stdio.h>
#include <string.h>

/* ---------------- PVD2 snapshot ---------------- */

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static float f32_from(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

static uint32_t f32_bits(float f)
{
    uint32_t bits;
    memcpy(&bits, &f, sizeof(bits));
    return bits;
}

int pvd_parse_snapshot(const uint8_t *buf, size_t len, pvd_snapshot_t *out)
{
    unsigned i, count;
    if (!buf || !out || len < PVD2_HEADER || memcmp(buf, PVD2_MAGIC, 4) != 0 || buf[4] != 1) return 0;
    count = buf[5];
    if (count == 0 || count > PVD_MAX_SIGNALS || len != PVD2_HEADER + 4u * count) return 0;
    memset(out, 0, sizeof(*out));
    out->count = (uint8_t)count;
    out->seq = rd32(buf + 8);
    out->ms = rd32(buf + 12);
    out->valid = (uint64_t)rd32(buf + 16) | (uint64_t)rd32(buf + 20) << 32;
    if (count < 64) out->valid &= ((uint64_t)1 << count) - 1;
    for (i = 0; i < count; i++) {
        float f = f32_from(rd32(buf + PVD2_HEADER + 4u * i));
        if (f != f) out->valid &= ~((uint64_t)1 << i);           /* NaN is never valid */
        out->value[i] = f;
    }
    return 1;
}

/* ---------------- catalog (same order as Pcm4acVehicleData.S_*) ---------------- */

const pvd_signal_t pvd_catalog[] = {
    { "Vehicle.Speed", "km/h" },
    { "Vehicle.Acceleration.Longitudinal", "raw" },
    { "Vehicle.Acceleration.Lateral", "raw" },
    { "Vehicle.AngularVelocity.Yaw", "raw" },
    { "Vehicle.Powertrain.CombustionEngine.Speed", "rpm" },
    { "Vehicle.Powertrain.CombustionEngine.Torque", "Nm" },
    { "Vehicle.Powertrain.CombustionEngine.Power", "kW" },
    { "Vehicle.Private.PCM4.BoostPressureAbsolute", "raw" },
    { "Vehicle.Private.PCM4.BoostPressureRelative", "raw" },
    { "Vehicle.Private.PCM4.BrakePressure", "raw" },
    { "Vehicle.Chassis.Accelerator.PedalPosition", "percent" },
    { "Vehicle.Chassis.SteeringWheel.Angle", "raw" },
    { "Vehicle.Chassis.Axle.Row1.Wheel.Left.Speed", "raw" },
    { "Vehicle.Chassis.Axle.Row1.Wheel.Right.Speed", "raw" },
    { "Vehicle.Chassis.Axle.Row2.Wheel.Left.Speed", "raw" },
    { "Vehicle.Chassis.Axle.Row2.Wheel.Right.Speed", "raw" },
    { "Vehicle.Private.PCM4.TorqueDistribution.FrontLeft", "raw" },
    { "Vehicle.Private.PCM4.TorqueDistribution.FrontRight", "raw" },
    { "Vehicle.Private.PCM4.TorqueDistribution.RearLeft", "raw" },
    { "Vehicle.Private.PCM4.TorqueDistribution.RearRight", "raw" },
    { "Vehicle.Private.PCM4.AllWheelDriveTorque", "raw" },
    { "Vehicle.Private.PCM4.Oversteer", "raw" },
    { "Vehicle.Private.PCM4.Understeer", "raw" },
    { "Vehicle.Private.PCM4.PowerMeter", "raw" },
    { "Vehicle.Private.PCM4.ShiftLight", "raw" },
    { "Vehicle.Powertrain.Transmission.CurrentGear", "raw" },
    { "Vehicle.Private.PCM4.RecommendedGear", "raw" },
    { "Vehicle.Powertrain.Transmission.Temperature", "raw" },
    { "Vehicle.LowVoltageBattery.CurrentVoltage", "V" },
    { "Vehicle.Chassis.Axle.Row1.Wheel.Left.Tire.Pressure", "raw" },
    { "Vehicle.Chassis.Axle.Row1.Wheel.Right.Tire.Pressure", "raw" },
    { "Vehicle.Chassis.Axle.Row2.Wheel.Left.Tire.Pressure", "raw" },
    { "Vehicle.Chassis.Axle.Row2.Wheel.Right.Tire.Pressure", "raw" },
    { "Vehicle.Powertrain.CombustionEngine.EOT", "celsius" },
    { "Vehicle.Powertrain.CombustionEngine.ECT", "celsius" },
    { "Vehicle.Powertrain.FuelSystem.Level", "raw" },
    { "Vehicle.Powertrain.Range", "km" },
    { "Vehicle.Exterior.AirTemperature", "celsius" },
    { "Vehicle.TraveledDistance", "km" },
    { "Vehicle.Private.PCM4.MaxLateralAccelerationLeft", "raw" },
    { "Vehicle.Private.PCM4.MaxLateralAccelerationRight", "raw" },
    { "Vehicle.Private.PCM4.MaxLongitudinalAcceleration", "raw" },
    { "Vehicle.Private.PCM4.MaxLongitudinalDeceleration", "raw" },
    { "Vehicle.Private.PCM4.MaxSpeed", "km/h" },
    { "Vehicle.Private.PCM4.IsReverseGear", "bool" },
    { "Vehicle.Chassis.ParkingBrake.IsEngaged", "bool" },
    { "Vehicle.Private.PCM4.IsDriverBraking", "bool" },
    { "Vehicle.Private.PCM4.Clutch", "raw" },
    { "Vehicle.ADAS.CruiseControl.IsActive", "bool" },
    { "Vehicle.Private.PCM4.IsStandstill", "bool" },
    { "Vehicle.Private.PCM4.FuelWarning", "bool" },
};
const unsigned pvd_catalog_count = sizeof(pvd_catalog) / sizeof(pvd_catalog[0]);

uint32_t pvd_catalog_hash(void)
{
    uint32_t h = 2166136261u;
    unsigned i;
    const char *p;
    for (i = 0; i < pvd_catalog_count; i++) {
        for (p = pvd_catalog[i].path; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
        h = (h ^ 0u) * 16777619u;
        for (p = pvd_catalog[i].unit; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
        h = (h ^ 0u) * 16777619u;
    }
    return h;
}

/* ---------------- SHA-256 (FIPS 180-4) ---------------- */

static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_block(pvd_sha256_t *c, const uint8_t *p)
{
    uint32_t w[64], a, b, d, e, f, g, h, cc, t1, t2;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (i = 0; i < 64; i++) {
        t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc));
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
    c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

void pvd_sha256_init(pvd_sha256_t *c)
{
    static const uint32_t iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(c->h, iv, sizeof(iv));
    c->bytes = 0;
    c->fill = 0;
}

void pvd_sha256_update(pvd_sha256_t *c, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    c->bytes += len;
    while (len) {
        size_t n = 64 - c->fill;
        if (n > len) n = len;
        memcpy(c->buf + c->fill, p, n);
        c->fill += n;
        p += n;
        len -= n;
        if (c->fill == 64) {
            sha256_block(c, c->buf);
            c->fill = 0;
        }
    }
}

void pvd_sha256_final(pvd_sha256_t *c, uint8_t out[32])
{
    uint64_t bits = c->bytes * 8u;
    uint8_t pad = 0x80, zero = 0, len[8];
    int i;
    pvd_sha256_update(c, &pad, 1);
    while (c->fill != 56) pvd_sha256_update(c, &zero, 1);
    for (i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    pvd_sha256_update(c, len, 8);
    for (i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(c->h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(c->h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(c->h[i] >> 8);
        out[4 * i + 3] = (uint8_t)c->h[i];
    }
}

void pvd_sha256(const void *data, size_t len, uint8_t out[32])
{
    pvd_sha256_t c;
    pvd_sha256_init(&c);
    pvd_sha256_update(&c, data, len);
    pvd_sha256_final(&c, out);
}

void pvd_hmac_sha256(const uint8_t *key, size_t key_len, const void *msg, size_t msg_len, uint8_t out[32])
{
    uint8_t k[64], pad[64], inner[32];
    pvd_sha256_t c;
    size_t i;
    memset(k, 0, sizeof(k));
    if (key_len > 64) pvd_sha256(key, key_len, k);
    else memcpy(k, key, key_len);
    for (i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    pvd_sha256_init(&c);
    pvd_sha256_update(&c, pad, 64);
    pvd_sha256_update(&c, msg, msg_len);
    pvd_sha256_final(&c, inner);
    for (i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    pvd_sha256_init(&c);
    pvd_sha256_update(&c, pad, 64);
    pvd_sha256_update(&c, inner, 32);
    pvd_sha256_final(&c, out);
}

/* ---------------- protocol ---------------- */

size_t pvd_frame(uint8_t *out, size_t out_max, uint8_t type, const uint8_t *payload, size_t len)
{
    if (len > PVD_MAX_PAYLOAD || out_max < PVD_FRAME_HEADER + len) return 0;
    out[0] = 'P';
    out[1] = 'V';
    out[2] = PVD_VERSION;
    out[3] = type;
    wr16(out + 4, (uint16_t)len);
    if (len) memcpy(out + PVD_FRAME_HEADER, payload, len);
    return PVD_FRAME_HEADER + len;
}

static int send_frame(pvd_session_t *s, uint8_t type, const uint8_t *payload, size_t len)
{
    uint8_t f[PVD_FRAME_HEADER + PVD_MAX_PAYLOAD];
    size_t n = pvd_frame(f, sizeof(f), type, payload, len);
    if (!n || s->host.send(s->host.ctx, f, n) != 0) return -1;
    return 0;
}

static void slog(pvd_session_t *s, const char *line)
{
    if (s->host.log) s->host.log(s->host.ctx, line);
}

static int send_error(pvd_session_t *s, uint8_t code, const char *text)
{
    uint8_t p[96];
    size_t n = strlen(text);
    if (n > sizeof(p) - 1) n = sizeof(p) - 1;
    p[0] = code;
    memcpy(p + 1, text, n);
    return send_frame(s, PVD_ERROR, p, n + 1);
}

void pvd_session_init(pvd_session_t *s, const pvd_host_t *host, int wired)
{
    memset(s, 0, sizeof(*s));
    s->host = *host;
    s->wired = wired ? 1 : 0;
    s->phase = PVD_S_HELLO;
}

static void key_id(const uint8_t key[PVD_KEY], uint8_t id[PVD_KEY_ID])
{
    uint8_t h[32];
    pvd_sha256(key, PVD_KEY, h);
    memcpy(id, h, PVD_KEY_ID);
}

static int handle_hello(pvd_session_t *s, const uint8_t *p, size_t n)
{
    uint8_t ack[1 + PVD_NONCE + PVD_KEY_ID + 2 + 4 + 1], key[PVD_KEY];
    int have_key;
    if (n < 1 + PVD_NONCE) {
        (void)send_error(s, PVD_ERR_FRAME, "short hello");
        return -1;
    }
    if (p[0] != PVD_VERSION) {
        (void)send_error(s, PVD_ERR_VERSION, "protocol version 1 only");
        return -1;
    }
    memcpy(s->app_nonce, p + 1, PVD_NONCE);
    if (s->host.random(s->host.ctx, s->car_nonce, PVD_NONCE) != 0) return -1;
    memset(ack, 0, sizeof(ack));
    ack[0] = PVD_VERSION;
    memcpy(ack + 1, s->car_nonce, PVD_NONCE);
    have_key = s->host.key(s->host.ctx, key) == 0;
    if (have_key) key_id(key, ack + 1 + PVD_NONCE);
    wr16(ack + 1 + PVD_NONCE + PVD_KEY_ID, (uint16_t)pvd_catalog_count);
    wr32(ack + 1 + PVD_NONCE + PVD_KEY_ID + 2, pvd_catalog_hash());
    ack[sizeof(ack) - 1] = (uint8_t)((s->host.pairing_open(s->host.ctx) ? PVD_FLAG_PAIRING_OPEN : 0) |
                                     (have_key ? PVD_FLAG_PAIRED : 0) | (s->wired ? PVD_FLAG_WIRED : 0));
    memset(key, 0, sizeof(key));
    s->phase = PVD_S_AUTH;
    return send_frame(s, PVD_HELLO_ACK, ack, sizeof(ack));
}

static int handle_auth(pvd_session_t *s, const uint8_t *p, size_t n)
{
    uint8_t key[PVD_KEY], msg[4 + 2 * PVD_NONCE], mac[32], status;
    unsigned diff = 0, i;
    if (n != 32) {
        (void)send_error(s, PVD_ERR_FRAME, "auth is 32 bytes");
        return -1;
    }
    if (s->host.key(s->host.ctx, key) != 0) {
        status = 2;
        return send_frame(s, PVD_AUTH_RESULT, &status, 1);
    }
    memcpy(msg, "PVD1", 4);
    memcpy(msg + 4, s->app_nonce, PVD_NONCE);
    memcpy(msg + 4 + PVD_NONCE, s->car_nonce, PVD_NONCE);
    pvd_hmac_sha256(key, PVD_KEY, msg, sizeof(msg), mac);
    memset(key, 0, sizeof(key));
    for (i = 0; i < 32; i++) diff |= (unsigned)(mac[i] ^ p[i]);
    if (diff == 0) {
        status = 0;
        s->phase = PVD_S_READY;
        slog(s, "session authenticated");
        return send_frame(s, PVD_AUTH_RESULT, &status, 1);
    }
    status = 1;
    s->auth_failures++;
    slog(s, "authentication failed");
    if (send_frame(s, PVD_AUTH_RESULT, &status, 1) != 0) return -1;
    return s->auth_failures >= PVD_MAX_AUTH_FAILURES ? -1 : 0;
}

static int handle_pair(pvd_session_t *s)
{
    uint8_t p[PVD_KEY + PVD_KEY_ID];
    int rc;
    if (!s->host.pairing_open(s->host.ctx) || s->host.key(s->host.ctx, p) != 0) {
        slog(s, "pairing refused (closed)");
        return send_error(s, PVD_ERR_PAIRING_CLOSED, "pairing closed");
    }
    key_id(p, p + PVD_KEY);
    rc = send_frame(s, PVD_PAIR, p, sizeof(p));
    memset(p, 0, sizeof(p));
    if (rc != 0) return -1;
    s->host.paired(s->host.ctx);
    s->phase = PVD_S_READY;
    slog(s, s->wired ? "paired over the cable" : "paired over Wi-Fi");
    return 0;
}

static int send_catalog(pvd_session_t *s)
{
    uint8_t p[PVD_MAX_PAYLOAD];
    size_t off = 6;
    unsigned i;
    wr16(p, (uint16_t)pvd_catalog_count);
    wr32(p + 2, pvd_catalog_hash());
    for (i = 0; i < pvd_catalog_count; i++) {
        size_t un = strlen(pvd_catalog[i].unit), pn = strlen(pvd_catalog[i].path);
        if (off + 4 + un + 1 + pn > sizeof(p)) return send_error(s, PVD_ERR_FRAME, "catalog too large");
        wr16(p + off, (uint16_t)i);
        p[off + 2] = 1;                       /* f32 */
        p[off + 3] = (uint8_t)un;
        memcpy(p + off + 4, pvd_catalog[i].unit, un);
        off += 4 + un;
        p[off] = (uint8_t)pn;
        memcpy(p + off + 1, pvd_catalog[i].path, pn);
        off += 1 + pn;
    }
    return send_frame(s, PVD_CATALOG, p, off);
}

static int handle_subscribe(pvd_session_t *s, const uint8_t *p, size_t n)
{
    size_t i;
    char line[64];
    unsigned count = 0;
    if (n % 3) return send_error(s, PVD_ERR_FRAME, "subscribe entries are 3 bytes");
    memset(s->rate, 0, sizeof(s->rate));
    memset(s->on_change, 0, sizeof(s->on_change));
    memset(s->next_due, 0, sizeof(s->next_due));
    s->sent_mask = 0;
    for (i = 0; i < n; i += 3) {
        unsigned id = (unsigned)(p[i] | p[i + 1] << 8), rate = p[i + 2];
        if (id >= pvd_catalog_count) continue;
        if (rate == 0) s->on_change[id] = 1;
        else s->rate[id] = (uint8_t)(rate > PVD_MAX_RATE_HZ ? PVD_MAX_RATE_HZ : rate);
        count++;
    }
    snprintf(line, sizeof(line), "subscribed to %u signals", count);
    slog(s, line);
    return 0;
}

static int handle_frame(pvd_session_t *s, uint8_t type, const uint8_t *p, size_t n)
{
    if (type == PVD_HELLO) {
        if (s->phase != PVD_S_HELLO) return send_error(s, PVD_ERR_SEQUENCE, "hello already done");
        return handle_hello(s, p, n);
    }
    if (s->phase == PVD_S_HELLO) {
        (void)send_error(s, PVD_ERR_SEQUENCE, "hello first");
        return -1;
    }
    if (type == PVD_PING) return send_frame(s, PVD_PONG, p, n);
    if (s->phase == PVD_S_AUTH) {
        if (type == PVD_AUTH) return handle_auth(s, p, n);
        if (type == PVD_PAIR_REQUEST) return handle_pair(s);
        return send_error(s, PVD_ERR_NOT_AUTHENTICATED, "authenticate first");
    }
    switch (type) {
    case PVD_CATALOG_REQUEST: return send_catalog(s);
    case PVD_SUBSCRIBE: return handle_subscribe(s, p, n);
    case PVD_AUTH:
    case PVD_PAIR_REQUEST: return send_error(s, PVD_ERR_SEQUENCE, "already authenticated");
    default: return send_error(s, PVD_ERR_UNKNOWN_TYPE, "unknown type");
    }
}

int pvd_session_feed(pvd_session_t *s, const uint8_t *data, size_t len)
{
    if (s->phase == PVD_S_CLOSED) return -1;
    while (len) {
        size_t need, take;
        if (s->rx_fill < PVD_FRAME_HEADER) need = PVD_FRAME_HEADER - s->rx_fill;
        else need = PVD_FRAME_HEADER + (size_t)(s->rx[4] | s->rx[5] << 8) - s->rx_fill;
        take = need < len ? need : len;
        memcpy(s->rx + s->rx_fill, data, take);
        s->rx_fill += take;
        data += take;
        len -= take;
        if (s->rx_fill == PVD_FRAME_HEADER) {
            size_t plen = (size_t)(s->rx[4] | s->rx[5] << 8);
            if (s->rx[0] != 'P' || s->rx[1] != 'V' || plen > PVD_MAX_PAYLOAD) {
                (void)send_error(s, PVD_ERR_FRAME, "bad frame");
                s->phase = PVD_S_CLOSED;
                return -1;
            }
            if (s->rx[2] != PVD_VERSION) {
                (void)send_error(s, PVD_ERR_VERSION, "protocol version 1 only");
                s->phase = PVD_S_CLOSED;
                return -1;
            }
        }
        if (s->rx_fill >= PVD_FRAME_HEADER &&
            s->rx_fill == PVD_FRAME_HEADER + (size_t)(s->rx[4] | s->rx[5] << 8)) {
            int rc = handle_frame(s, s->rx[3], s->rx + PVD_FRAME_HEADER, s->rx_fill - PVD_FRAME_HEADER);
            s->rx_fill = 0;
            if (rc != 0) {
                s->phase = PVD_S_CLOSED;
                return -1;
            }
        }
    }
    return 0;
}

int pvd_session_tick(pvd_session_t *s, const pvd_snapshot_t *snap, uint64_t now_ms)
{
    uint8_t p[4 + PVD_MAX_SIGNALS * 6];
    size_t off = 4;
    unsigned i;
    if (s->phase != PVD_S_READY || !snap) return 0;
    wr32(p, snap->ms);
    for (i = 0; i < pvd_catalog_count && i < PVD_MAX_SIGNALS; i++) {
        uint64_t bit = (uint64_t)1 << i;
        int valid = i < snap->count && (snap->valid & bit) != 0, due = 0;
        float v = valid ? snap->value[i] : 0.0f;
        if (s->rate[i]) {
            if (now_ms >= s->next_due[i]) {
                due = 1;
                s->next_due[i] = now_ms + 1000u / s->rate[i];
            }
        } else if (s->on_change[i]) {
            due = !(s->sent_mask & bit) || ((s->sent_valid & bit) != 0) != valid ||
                  (valid && f32_bits(s->sent_value[i]) != f32_bits(v));
        }
        if (!due) continue;
        s->sent_mask |= bit;
        if (valid) s->sent_valid |= bit; else s->sent_valid &= ~bit;
        s->sent_value[i] = v;
        if (valid) {
            wr16(p + off, (uint16_t)i);
            wr32(p + off + 2, f32_bits(v));
            off += 6;
        } else {
            wr16(p + off, (uint16_t)(i | PVD_INVALID_BIT));
            off += 2;
        }
    }
    if (off == 4) return 0;
    s->data_frames++;
    return send_frame(s, PVD_DATA, p, off);
}

/* ---------------- Apple vehicle motion sentences ---------------- */

static size_t finish_sentence(char *out, size_t out_max, size_t w)
{
    uint8_t ck = 0;
    size_t i;
    int r;
    for (i = 1; i < w; i++) ck ^= (uint8_t)out[i];
    r = snprintf(out + w, out_max - w, "*%02X", ck);
    if (r < 0 || (size_t)r >= out_max - w) return 0;
    return w + (size_t)r;
}

static size_t motion_samples(char *out, size_t out_max, size_t w, const pvd_motion_sample_t *s, size_t n,
                             const char *fmt)
{
    size_t i;
    for (i = 0; i < n; i++) {
        uint64_t dt = s[i].t_ms >= s[0].t_ms ? s[i].t_ms - s[0].t_ms : 0;
        unsigned long cs = (unsigned long)((dt + 5u) / 10u);
        int r = snprintf(out + w, out_max - w, ",%lu.%02lu", cs / 100u, cs % 100u);
        if (r < 0 || (size_t)r >= out_max - w) return 0;
        w += (size_t)r;
        r = snprintf(out + w, out_max - w, fmt, (double)s[i].x, (double)s[i].y, (double)s[i].z);
        if (r < 0 || (size_t)r >= out_max - w) return 0;
        w += (size_t)r;
    }
    return w;
}

size_t pvd_format_paacd(char *out, size_t out_max, const pvd_motion_sample_t *s, size_t n)
{
    uint64_t ref;
    int r;
    size_t w;
    if (!out || !s || n == 0 || n > PVD_MOTION_MAX_SAMPLES) return 0;
    ref = s[0].t_ms % 86400000u;
    r = snprintf(out, out_max, "$PAACD,%lu.%03u,%.5f,%u", (unsigned long)(ref / 1000u), (unsigned)(ref % 1000u),
                 PVD_STANDARD_GRAVITY, (unsigned)n);
    if (r < 0 || (size_t)r >= out_max) return 0;
    w = motion_samples(out, out_max, (size_t)r, s, n, ",%.4f,%.4f,%.4f");
    return w ? finish_sentence(out, out_max, w) : 0;
}

size_t pvd_format_pagcd(char *out, size_t out_max, const pvd_motion_sample_t *s, size_t n)
{
    uint64_t ref;
    int r;
    size_t w;
    if (!out || !s || n == 0 || n > PVD_MOTION_MAX_SAMPLES) return 0;
    ref = s[0].t_ms % 86400000u;
    r = snprintf(out, out_max, "$PAGCD,%lu.%03u,%u", (unsigned long)(ref / 1000u), (unsigned)(ref % 1000u),
                 (unsigned)n);
    if (r < 0 || (size_t)r >= out_max) return 0;
    w = motion_samples(out, out_max, (size_t)r, s, n, ",%.3f,%.3f,%.3f");
    return w ? finish_sentence(out, out_max, w) : 0;
}

int pvd_motion_map_parse(const char *signs, const char *yaw_unit, const char *acc_unit, pvd_motion_map_t *out)
{
    int *dst[3];
    int i;
    if (!out) return 0;
    dst[0] = &out->sign_long; dst[1] = &out->sign_lat; dst[2] = &out->sign_yaw;
    if (!signs || !*signs) signs = "+++";
    if (strlen(signs) != 3) return 0;
    for (i = 0; i < 3; i++) {
        if (signs[i] == '+') *dst[i] = 1;
        else if (signs[i] == '-') *dst[i] = -1;
        else return 0;
    }
    if (!yaw_unit || !*yaw_unit || !strcmp(yaw_unit, "deg")) out->yaw_scale = 1.0;
    else if (!strcmp(yaw_unit, "rad")) out->yaw_scale = 57.29577951308232;
    else return 0;
    if (!acc_unit || !*acc_unit || !strcmp(acc_unit, "ms2")) out->acc_scale = 1.0;
    else if (!strcmp(acc_unit, "g")) out->acc_scale = PVD_STANDARD_GRAVITY;
    else return 0;
    return 1;
}

int pvd_motion_from_snapshot(const pvd_snapshot_t *snap, const pvd_motion_map_t *map, uint64_t t_ms,
                             pvd_motion_sample_t *acc, pvd_motion_sample_t *gyro)
{
    uint64_t need = (uint64_t)1 << PVD_SPEED | (uint64_t)1 << PVD_ACC_LONG | (uint64_t)1 << PVD_ACC_LAT |
                    (uint64_t)1 << PVD_YAW;
    double along, alat, yaw;
    if (!snap || !map || snap->count <= PVD_YAW || (snap->valid & need) != need) return 0;
    along = map->sign_long * snap->value[PVD_ACC_LONG] * map->acc_scale / PVD_STANDARD_GRAVITY;
    alat = map->sign_lat * snap->value[PVD_ACC_LAT] * map->acc_scale / PVD_STANDARD_GRAVITY;
    yaw = map->sign_yaw * snap->value[PVD_YAW] * map->yaw_scale;
    /* Physical plausibility: a road car stays well inside 3 g and 180 deg/s. */
    if (along < -3.0 || along > 3.0 || alat < -3.0 || alat > 3.0 || yaw < -180.0 || yaw > 180.0) return 0;
    acc->t_ms = gyro->t_ms = t_ms;
    acc->x = (float)along;
    acc->y = (float)alat;
    acc->z = 1.0f;                            /* specific force of gravity, z up; no vertical sensor */
    gyro->x = 0.0f;
    gyro->y = 0.0f;
    gyro->z = (float)yaw;
    return 1;
}
