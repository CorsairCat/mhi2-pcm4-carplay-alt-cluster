/*
 * pcm4-iap2-vehicle: vehicle data to a wired iPhone through the stock iAP2 stack.
 *
 * On wired CarPlay the iAP2 session belongs to the stock mm-ipod driver
 * (ipod-drvr-iap2.so); stock dio_manager talks to it with libiap2client.
 * This helper is one more libiap2client client. It reads the vehicle snapshot
 * that the HMI add-on (local.pcm4.Pcm4acVehicleData) writes, and offers it to the
 * driver:
 *
 *   iap2_vehicle_update(range, outsidetemp, rangewarn)  -> VehicleStatusUpdate
 *   iap2_gps_data_send("$PASCD,...")                     -> LocationInformation
 *
 * The driver itself checks that the phone asked for each item (StartVehicle-
 * StatusUpdates, StartLocationInformation with VehicleSpeedData) and that the
 * identification advertised it ([vehicle] and [location] types=...PASCD in the
 * iap2.cfg overlay). A refused call only means "not now"; the helper backs off.
 *
 * The snapshot file is "PVD1" + the 14-byte CMD_VEHICLE payload of
 * hook/vehicle/vehicle_hook.h (little-endian):
 *   [ver=1][valid][u16 speed cm/s][u8 gear][u16 range km][i16 temp 0.1 C]
 *   [u8 warn][u32 ms]
 * The wireless hook reads the same file, so both links send the same values.
 *
 * A19 (opt-in, IAP2_VEHICLE_MOTION=1): $PAGCD / $PAACD from the PVD2 snapshot
 * (/tmp/pcm4-vdata.bin, --vdata) through the same iap2_gps_data_send; the driver offers
 * them only when the overlay lists PAGCD,PAACD and the phone asked (0xFFFA params 5/6).
 * Signs and units: CP_MOTION_SIGNS / CP_MOTION_YAW_UNIT / CP_MOTION_ACC_UNIT.
 *
 * No phone identifiers are logged.
 */
#define _GNU_SOURCE
#include "pcm4_iap2_vehicle.h"
#include "pcm4_vdata.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ---------------- pure helpers (host-tested) ---------------- */

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

int pv_parse(const uint8_t *buf, size_t len, pv_state_t *out)
{
    const uint8_t *p;
    if (!buf || !out || len != PV_FILE_LEN || memcmp(buf, PV_MAGIC, 4) != 0) return 0;
    p = buf + 4;
    if (p[0] != 1) return 0;
    memset(out, 0, sizeof(*out));
    out->valid = p[1];
    out->speed_cms = le16(p + 2);
    out->gear = p[4];
    out->range_km = le16(p + 5);
    out->temp_dc = (int16_t)le16(p + 7);
    out->warn = p[9] ? 1 : 0;
    out->stamp = (uint32_t)p[10] | (uint32_t)p[11] << 8 | (uint32_t)p[12] << 16 | (uint32_t)p[13] << 24;
    return 1;
}

/* Rounded whole degrees C (the iAP2 OutsideTemperature unit). */
int pv_temp_c(int16_t dc)
{
    return dc >= 0 ? (dc + 5) / 10 : -((-dc + 5) / 10);
}

size_t pv_status_pairs(const pv_state_t *s, char keys[3][12], char values[3][12])
{
    size_t n = 0;
    if (s->valid & PV_VALID_RANGE) {
        strcpy(keys[n], "range");
        snprintf(values[n], 12, "%u", (unsigned)s->range_km);
        n++;
    }
    if (s->valid & PV_VALID_TEMP) {
        strcpy(keys[n], "outsidetemp");
        snprintf(values[n], 12, "%d", pv_temp_c(s->temp_dc));
        n++;
    }
    if (s->valid & PV_VALID_WARNING) {
        strcpy(keys[n], "rangewarn");
        strcpy(values[n], s->warn ? "true" : "false");
        n++;
    }
    return n;
}

int pv_status_differs(const pv_state_t *a, const pv_state_t *b)
{
    uint8_t m = PV_VALID_RANGE | PV_VALID_TEMP | PV_VALID_WARNING;
    if ((a->valid & m) != (b->valid & m)) return 1;
    if ((a->valid & PV_VALID_RANGE) && a->range_km != b->range_km) return 1;
    if ((a->valid & PV_VALID_TEMP) && pv_temp_c(a->temp_dc) != pv_temp_c(b->temp_dc)) return 1;
    if ((a->valid & PV_VALID_WARNING) && a->warn != b->warn) return 1;
    return 0;
}

static char pascd_state(const pv_sample_t *s, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) if (s[i].gear == PV_GEAR_REVERSE) return 'R';
    switch (s[n - 1].gear) {
    case PV_GEAR_DRIVE: return 'D';
    case PV_GEAR_NEUTRAL: return 'N';
    case PV_GEAR_PARK: return 'P';
    default: return 'U';
    }
}

/* Same sentence as hook/vehicle veh_format_pascd (MFi R32 41.1.2). */
size_t pv_format_pascd(char *out, size_t out_max, const pv_sample_t *s, size_t n)
{
    uint64_t ref;
    size_t w, i;
    int r;
    uint8_t ck = 0;
    if (!out || !s || n == 0 || n > PV_MAX_SAMPLES) return 0;
    ref = s[0].t_ms % 86400000u;
    r = snprintf(out, out_max, "$PASCD,%lu.%03u,C,%c,0,%u", (unsigned long)(ref / 1000u),
                 (unsigned)(ref % 1000u), pascd_state(s, n), (unsigned)n);
    if (r < 0 || (size_t)r >= out_max) return 0;
    w = (size_t)r;
    for (i = 0; i < n; i++) {
        uint64_t dt = s[i].t_ms >= s[0].t_ms ? s[i].t_ms - s[0].t_ms : 0;
        unsigned long cs = (unsigned long)((dt + 5u) / 10u);
        r = snprintf(out + w, out_max - w, ",%lu.%02lu,%lu.%03lu", cs / 100u, cs % 100u,
                     (unsigned long)(s[i].speed_mms / 1000u), (unsigned long)(s[i].speed_mms % 1000u));
        if (r < 0 || (size_t)r >= out_max - w) return 0;
        w += (size_t)r;
    }
    for (i = 1; i < w; i++) ck ^= (uint8_t)out[i];
    r = snprintf(out + w, out_max - w, "*%02X", ck);
    if (r < 0 || (size_t)r >= out_max - w) return 0;
    return w + (size_t)r;
}

#ifndef PV_NO_MAIN

/* ---------------- stock client binding ---------------- */

typedef void *(*iap2_connect_fn)(const char *path, int flags);
typedef void (*iap2_disconnect_fn)(void *h);
typedef int (*iap2_vehicle_update_fn)(void *h, void *dict);
typedef int (*iap2_gps_data_send_fn)(void *h, const char *nmea);
typedef void *(*strm_dict_new_fn)(int hint);
typedef void *(*strm_dict_set_fn)(void *dict, const char *key, const char *value);
typedef int (*strm_dict_destroy_fn)(void *dict);

static struct {
    iap2_connect_fn connect;
    iap2_disconnect_fn disconnect;
    iap2_vehicle_update_fn vehicle_update;
    iap2_gps_data_send_fn gps_send;
    strm_dict_new_fn dict_new;
    strm_dict_set_fn dict_set;
    strm_dict_destroy_fn dict_destroy;
} api;

static FILE *logf;
static volatile sig_atomic_t stop_requested;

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

static int bind_api(void)
{
    void *client = dlopen("libiap2client.so.1", RTLD_NOW);
    void *strm = dlopen("libstrm.so.1", RTLD_NOW);
    if (!client || !strm) {
        logline("stock iAP2 client unavailable: %s", dlerror());
        return 0;
    }
    api.connect = (iap2_connect_fn)dlsym(client, "iap2_connect");
    api.disconnect = (iap2_disconnect_fn)dlsym(client, "iap2_disconnect");
    api.vehicle_update = (iap2_vehicle_update_fn)dlsym(client, "iap2_vehicle_update");
    api.gps_send = (iap2_gps_data_send_fn)dlsym(client, "iap2_gps_data_send");
    api.dict_new = (strm_dict_new_fn)dlsym(strm, "strm_dict_new");
    api.dict_set = (strm_dict_set_fn)dlsym(strm, "strm_dict_set");
    api.dict_destroy = (strm_dict_destroy_fn)dlsym(strm, "strm_dict_destroy");
    if (!api.connect || !api.disconnect || !api.vehicle_update || !api.gps_send ||
        !api.dict_new || !api.dict_set || !api.dict_destroy) {
        logline("stock iAP2 client lacks an expected symbol");
        return 0;
    }
    return 1;
}

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static int read_snapshot(const char *path, pv_state_t *out)
{
    uint8_t buf[PV_FILE_LEN + 1];
    ssize_t n;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    n = read(fd, buf, sizeof(buf));
    close(fd);
    return n == (ssize_t)PV_FILE_LEN && pv_parse(buf, (size_t)n, out);
}

static int send_status(void *h, const pv_state_t *s)
{
    char keys[3][12], values[3][12];
    size_t n = pv_status_pairs(s, keys, values), i;
    void *dict;
    int rc;
    if (!n) return 0;
    dict = api.dict_new(4);
    for (i = 0; dict && i < n; i++) dict = api.dict_set(dict, keys[i], values[i]);
    if (!dict) return -1;
    rc = api.vehicle_update(h, dict);
    api.dict_destroy(dict);
    return rc;
}

static void on_signal(int sig) { (void)sig; stop_requested = 1; }

/* ---------------- A19 motion ---------------- */

static struct {
    int on;
    const char *path;
    pvd_motion_map_t map;
    pvd_motion_sample_t acc[PVD_MOTION_MAX_SAMPLES], gyro[PVD_MOTION_MAX_SAMPLES];
    size_t n;
    uint32_t seq;
    int have_seq;
    uint64_t retry;
    unsigned ok, refused;
} motion;

static int env_on(const char *name)
{
    const char *v = getenv(name);
    return v && (!strcmp(v, "1") || !strcmp(v, "on") || !strcmp(v, "true") || !strcmp(v, "yes"));
}

static void motion_tick(void *h, uint64_t now)
{
    uint8_t buf[PVD2_HEADER + 4u * PVD_MAX_SIGNALS + 1];
    pvd_snapshot_t snap;
    pvd_motion_sample_t a, g;
    ssize_t len;
    int fd = open(motion.path, O_RDONLY);
    if (fd < 0) return;
    len = read(fd, buf, sizeof(buf));
    close(fd);
    if (len <= 0 || !pvd_parse_snapshot(buf, (size_t)len, &snap)) return;
    if (motion.have_seq && snap.seq == motion.seq) return;
    motion.seq = snap.seq;
    motion.have_seq = 1;
    if (!pvd_motion_from_snapshot(&snap, &motion.map, now, &a, &g)) {
        motion.n = 0;
        return;
    }
    if (motion.n && (now < motion.acc[motion.n - 1].t_ms || now - motion.acc[0].t_ms > 2000u)) motion.n = 0;
    motion.acc[motion.n] = a;
    motion.gyro[motion.n] = g;
    motion.n++;
    if (motion.n < PVD_MOTION_MAX_SAMPLES && now - motion.acc[0].t_ms < PV_PASCD_SPAN_MS) return;
    if (now >= motion.retry) {
        char gs[PVD_MOTION_SENTENCE_MAX], as[PVD_MOTION_SENTENCE_MAX];
        size_t gl = pvd_format_pagcd(gs, sizeof(gs), motion.gyro, motion.n);
        size_t al = pvd_format_paacd(as, sizeof(as), motion.acc, motion.n);
        int grc = gl ? api.gps_send(h, gs) : -1, arc = al ? api.gps_send(h, as) : -1;
        if (grc == 0 || arc == 0) {
            if (!motion.ok++) logline("first motion accepted: gyro %s, accelerometer %s; %s",
                                      grc == 0 ? "yes" : "no", arc == 0 ? "yes" : "no", grc == 0 ? gs : as);
        } else {
            if (!motion.refused++) logline("motion refused by driver (errno %d): phone did not ask, or overlay lacks PAGCD/PAACD", errno);
            motion.retry = now + PV_REFUSED_BACKOFF_MS;
        }
    }
    motion.n = 0;
}

int main(int argc, char **argv)
{
    const char *snapshot = PV_DEFAULT_FILE;
    const char *devices[] = { "/dev/ipod0", "/dev/ipod1" };
    const char *device = NULL;
    void *h = NULL;
    pv_state_t cur, sent;
    pv_sample_t samples[PV_MAX_SAMPLES];
    size_t nsamples = 0;
    uint32_t last_stamp = 0;
    uint64_t status_at = 0, status_retry = 0, pascd_retry = 0, connect_retry = 0;
    unsigned status_ok = 0, pascd_ok = 0, status_refused = 0, pascd_refused = 0;
    int have_sent = 0, i;

    motion.path = PVD2_DEFAULT_FILE;
    for (i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--file")) snapshot = argv[i + 1];
        else if (!strcmp(argv[i], "--vdata")) motion.path = argv[i + 1];
        else if (!strcmp(argv[i], "--log")) logf = fopen(argv[i + 1], "a");
    }
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGPIPE, SIG_IGN);
    if (!bind_api()) return 69;
    motion.on = env_on("IAP2_VEHICLE_MOTION");
    if (motion.on && !pvd_motion_map_parse(getenv("CP_MOTION_SIGNS"), getenv("CP_MOTION_YAW_UNIT"),
                                           getenv("CP_MOTION_ACC_UNIT"), &motion.map)) {
        logline("motion settings invalid: motion off");
        motion.on = 0;
    }
    logline("started: snapshot %s, motion %s", snapshot, motion.on ? "on" : "off");
    memset(&sent, 0, sizeof(sent));

    while (!stop_requested) {
        uint64_t now;
        usleep((motion.on ? 100u : PV_POLL_MS) * 1000u);
        now = now_ms();
        if (!h) {
            if (now < connect_retry) continue;
            connect_retry = now + 2000u;
            for (i = 0; i < 2 && !h; i++) {
                if (access(devices[i], F_OK) != 0) continue;
                h = api.connect(devices[i], O_RDWR);
                device = devices[i];
            }
            if (!h) continue;
            logline("connected to %s", device);
            have_sent = 0;
            nsamples = 0;
            status_retry = pascd_retry = 0;
        }
        if (access(device, F_OK) != 0) {
            logline("%s gone: status sent %u refused %u, PASCD sent %u refused %u, motion sent %u refused %u",
                    device, status_ok, status_refused, pascd_ok, pascd_refused, motion.ok, motion.refused);
            api.disconnect(h);
            h = NULL;
            status_ok = pascd_ok = status_refused = pascd_refused = 0;
            motion.ok = motion.refused = 0;
            motion.n = 0;
            motion.retry = 0;
            continue;
        }
        if (motion.on) motion_tick(h, now);
        if (!read_snapshot(snapshot, &cur) || cur.stamp == last_stamp) continue;
        last_stamp = cur.stamp;

        /* VehicleStatus: on change, else every 10 s; 10 s back-off after a refusal. */
        if (now >= status_retry && (!have_sent || pv_status_differs(&cur, &sent) ||
                                    now - status_at >= PV_STATUS_REPEAT_MS)) {
            int rc = send_status(h, &cur);
            if (rc == 0 && (cur.valid & (PV_VALID_RANGE | PV_VALID_TEMP | PV_VALID_WARNING))) {
                if (!status_ok++)
                    logline("first VehicleStatus accepted: range=%u temp=%d warn=%u valid=0x%02x",
                            (unsigned)cur.range_km, pv_temp_c(cur.temp_dc), (unsigned)cur.warn, cur.valid);
                sent = cur;
                have_sent = 1;
                status_at = now;
            } else if (rc != 0) {
                if (!status_refused++) logline("VehicleStatus refused by driver (errno %d)", errno);
                status_retry = now + PV_REFUSED_BACKOFF_MS;
            }
        }

        /* PASCD: batch samples about 1 s, then offer one sentence. */
        if (!(cur.valid & PV_VALID_SPEED)) {
            nsamples = 0;
            continue;
        }
        if (nsamples && (now < samples[nsamples - 1].t_ms || now - samples[0].t_ms > 2000u)) nsamples = 0;
        samples[nsamples].t_ms = now;
        samples[nsamples].speed_mms = (uint32_t)cur.speed_cms * 10u;
        samples[nsamples].gear = (cur.valid & PV_VALID_GEAR) ? cur.gear : 0;
        nsamples++;
        if (nsamples < PV_MAX_SAMPLES && now - samples[0].t_ms < PV_PASCD_SPAN_MS) continue;
        if (now >= pascd_retry) {
            char sentence[200];
            size_t len = pv_format_pascd(sentence, sizeof(sentence), samples, nsamples);
            if (len && api.gps_send(h, sentence) == 0) {
                if (!pascd_ok++) logline("first PASCD accepted: %s", sentence);
            } else if (len) {
                if (!pascd_refused++) logline("PASCD refused by driver (errno %d)", errno);
                pascd_retry = now + PV_REFUSED_BACKOFF_MS;
            }
        }
        nsamples = 0;
    }
    if (h) api.disconnect(h);
    logline("stopped");
    return 0;
}

#endif /* PV_NO_MAIN */
