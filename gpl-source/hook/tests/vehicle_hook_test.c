/* vehicle_hook: $PASCD equals the MFi R32 41.3.3 examples byte for byte, VehicleStatusUpdate
 * and the Identify components follow MFi R29 97-19..97-21 / 97-161..97-162, and the module
 * flow (start/stop, 1 Hz limit, batching, stock-PASCD fallback, undeclared messages) runs on stubs. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vehicle/vehicle_hook.h"
#include "vehicle/pcm4_vdata.h"

void veh_test_set_clock(uint64_t (*fn)(void));
void veh_test_set_config(bool status_on, bool speed_on, uint8_t engine);
uint8_t veh_env_engine(void);
void veh_test_set_motion(bool on, const pvd_motion_map_t* map);
void veh_on_motion_batch(const veh_motion_batch_t* b);
void veh_motion_tick(void);

/* ---- framework stubs ---- */
static bus_handler_t cmd_handler;
static bool status_sub_sticky;
static uint8_t status_sub_last = 0xFF;
static int status_sub_events;
hook_result_t bus_on(uint16_t t, bus_handler_t h, void* c) { (void)c; if (t == CMD_VEHICLE) cmd_handler = h; return HOOK_OK; }
void bus_off(uint16_t t) { (void)t; }
void bus_set_sticky(uint16_t type, bool sticky) {
    if (type == EVT_VEHICLE_STATUS_SUB) status_sub_sticky = sticky;
}
hook_result_t bus_send(uint16_t type, uint8_t flags, const uint8_t* payload, uint32_t len) {
    if (type == EVT_VEHICLE_STATUS_SUB) {
        assert((flags & (BUS_FLAG_BINARY | BUS_FLAG_STICKY)) == (BUS_FLAG_BINARY | BUS_FLAG_STICKY));
        assert(payload && len == 1);
        status_sub_last = *(const uint8_t*)payload;
        status_sub_events++;
    }
    return HOOK_OK;
}
static uint16_t sent_msg[16];
static uint8_t sent_payload[16][512];
static size_t sent_len[16];
static int sent_count;
static uint64_t now_ms = 5000;
/* A21 rate check: every $PAGCD / $PAACD is at least 1000 ms after the previous one. */
static unsigned pagcd_total, paacd_total;
static uint64_t pagcd_last, paacd_last;
static bool pagcd_any, paacd_any;
static void motion_rate(const uint8_t* p, size_t n) {
    if (n < 10) return;
    if (!memcmp(p + 4, "$PAGCD", 6)) {
        assert(!pagcd_any || now_ms - pagcd_last >= 1000);
        pagcd_any = true; pagcd_last = now_ms; pagcd_total++;
    } else if (!memcmp(p + 4, "$PAACD", 6)) {
        assert(!paacd_any || now_ms - paacd_last >= 1000);
        paacd_any = true; paacd_last = now_ms; paacd_total++;
    }
}
hook_result_t hook_inject_message(uint16_t m, const uint8_t* p, size_t n) {
    if (m == 0xFFFB) motion_rate(p, n);
    assert(sent_count < 16 && n <= 512);
    sent_msg[sent_count] = m; sent_len[sent_count] = n; memcpy(sent_payload[sent_count], p, n);
    sent_count++;
    return HOOK_OK;
}
static uint8_t big[1024];
static const uint8_t* grow_src;
/* The real NmeArray is 32-bit ARM { base@+0, len@+4, cap@+8 }; the host test only checks
 * that the module grows through the framework and patches the grown copy. */
uint8_t* hook_identify_grow(hook_context_t* ctx, size_t len, size_t new_len, size_t* cap) {
    (void)ctx;
    if (new_len > sizeof(big)) return NULL;
    memcpy(big, grow_src, len);
    *cap = sizeof(big);
    return big;
}
static uint64_t clock_stub(void) { return now_ms; }

static void cmd(uint16_t speed_cms, uint8_t gear, uint16_t range, int16_t temp_dc, bool warn, uint8_t valid) {
    uint8_t p[VEH_CMD_LEN] = { 1, valid, (uint8_t)speed_cms, (uint8_t)(speed_cms >> 8), gear,
                               (uint8_t)range, (uint8_t)(range >> 8), (uint8_t)temp_dc,
                               (uint8_t)((uint16_t)temp_dc >> 8), warn ? 1 : 0, 0, 0, 0, 0 };
    cmd_handler(CMD_VEHICLE, BUS_FLAG_BINARY, p, sizeof(p), NULL);
}

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void putf(uint8_t* p, float f) {
    union { float f; uint32_t u; } v;
    v.f = f;
    put32(p, v.u);
}
/* A PVM1 file of n window means, 200 ms apart, the newest written now. */
static size_t pvm1(uint8_t* b, uint32_t seq, bool cal, size_t n, float along, float alat, float yaw) {
    size_t i;
    memcpy(b, "PVM1", 4); b[4] = 1; b[5] = (uint8_t)n; b[6] = cal ? 1 : 0; b[7] = 0;
    put32(b + 8, seq);
    for (i = 0; i < n; i++) {
        put32(b + 12 + 16 * i, (uint32_t)(200 * (n - 1 - i)));
        putf(b + 16 + 16 * i, along); putf(b + 20 + 16 * i, alat); putf(b + 24 + 16 * i, yaw);
    }
    return 12 + 16 * n;
}
static void batch(uint32_t seq, bool cal, size_t n, float along, float alat, float yaw) {
    uint8_t b[VEH_MOTION_FILE_MAX];
    veh_motion_batch_t m;
    size_t len = pvm1(b, seq, cal, n, along, alat, yaw);
    assert(veh_parse_motion(b, len, &m) && m.seq == seq && m.n == n && m.calibrated == cal);
    veh_on_motion_batch(&m);
}

static void deliver(hook_context_t* ctx, msg_direction_t dir, uint16_t id, const uint8_t* p, size_t n) {
    iap2_frame_t f;
    memset(&f, 0, sizeof(f));
    f.msgid = id; f.payload = n ? p : NULL; f.payload_len = n;
    ctx->direction = dir;
    (void)vehicle_module_def.on_message(ctx, &f);
}

int main(void) {
    char s[256];
    veh_sample_t v[10];
    size_t i, n;
    hook_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));

    /* MFi R32 41.3.3, examples 1 and 2: 10 Hz samples, one sentence per second. */
    for (i = 0; i < 10; i++) { v[i].t_ms = 1000001 + 100 * i; v[i].speed_mms = (uint32_t)(123 + 1000 * i); v[i].gear = VEH_GEAR_DRIVE; }
    n = veh_format_pascd(s, sizeof(s), v, 10);
    assert(n == strlen(s) && !strcmp(s, "$PASCD,1000.001,C,D,0,10,0.00,0.123,0.10,1.123,0.20,2.123,0.30,3.123,0.40,"
                                       "4.123,0.50,5.123,0.60,6.123,0.70,7.123,0.80,8.123,0.90,9.123*41"));
    v[3].gear = VEH_GEAR_REVERSE;                    /* reverse at any time in the interval -> R */
    n = veh_format_pascd(s, sizeof(s), v, 10);
    assert(!strcmp(s + n - 3, "*57") && strstr(s, ",C,R,0,10,"));
    v[0].t_ms = 86400000ull + 1500; v[0].gear = VEH_GEAR_UNKNOWN;   /* daily rollover, unknown gear */
    assert(veh_format_pascd(s, sizeof(s), v, 1) && !strncmp(s, "$PASCD,1.500,C,U,0,1,0.00,0.123*", 32));
    v[0].gear = VEH_GEAR_NEUTRAL;
    assert(veh_format_pascd(s, sizeof(s), v, 1) && !strncmp(s, "$PASCD,1.500,C,N,0,1,0.00,0.123*", 32));
    v[0].gear = VEH_GEAR_PARK;
    assert(veh_format_pascd(s, sizeof(s), v, 1) && !strncmp(s, "$PASCD,1.500,C,P,0,1,0.00,0.123*", 32));
    assert(veh_format_pascd(s, 20, v, 10) == 0 && veh_format_pascd(s, sizeof(s), v, 0) == 0);
    assert(veh_format_pascd(s, sizeof(s), v, 11) == 0);

    /* IAP2_VEHICLE_ENGINE accepts "0".."3" alongside named strings. */
    unsetenv("IAP2_VEHICLE_ENGINE"); assert(veh_env_engine() == VEH_ENGINE_GASOLINE);
    setenv("IAP2_VEHICLE_ENGINE", "0", 1); assert(veh_env_engine() == VEH_ENGINE_GASOLINE);
    setenv("IAP2_VEHICLE_ENGINE", "1", 1); assert(veh_env_engine() == VEH_ENGINE_DIESEL);
    setenv("IAP2_VEHICLE_ENGINE", "2", 1); assert(veh_env_engine() == VEH_ENGINE_ELECTRIC);
    setenv("IAP2_VEHICLE_ENGINE", "3", 1); assert(veh_env_engine() == VEH_ENGINE_CNG);
    setenv("IAP2_VEHICLE_ENGINE", "gasoline", 1); assert(veh_env_engine() == VEH_ENGINE_GASOLINE);
    setenv("IAP2_VEHICLE_ENGINE", "diesel", 1); assert(veh_env_engine() == VEH_ENGINE_DIESEL);
    setenv("IAP2_VEHICLE_ENGINE", "electric", 1); assert(veh_env_engine() == VEH_ENGINE_ELECTRIC);
    setenv("IAP2_VEHICLE_ENGINE", "cng", 1); assert(veh_env_engine() == VEH_ENGINE_CNG);
    setenv("IAP2_VEHICLE_ENGINE", "bogus", 1); assert(veh_env_engine() == VEH_ENGINE_GASOLINE);
    unsetenv("IAP2_VEHICLE_ENGINE");

    /* VehicleStatusUpdate: only wanted and valid fields; -0.6 C rounds to -1. */
    {
        veh_cmd_t st = { VEH_VALID_RANGE | VEH_VALID_TEMP | VEH_VALID_WARNING, 0, 0, 412, -6, true };
        static const uint8_t want_all[] = { 0x00, 0x06, 0x00, 0x03, 0x01, 0x9C,  0x00, 0x06, 0x00, 0x04, 0xFF, 0xFF,
                                            0x00, 0x05, 0x00, 0x06, 0x01 };
        uint8_t out[64];
        n = veh_build_status_update(out, sizeof(out), VEH_WANT_RANGE | VEH_WANT_TEMP | VEH_WANT_WARNING, &st);
        assert(n == sizeof(want_all) && !memcmp(out, want_all, n));
        st.valid = VEH_VALID_TEMP; st.temp_dc = 215;
        n = veh_build_status_update(out, sizeof(out), VEH_WANT_RANGE | VEH_WANT_TEMP, &st);
        assert(n == 6 && out[3] == 4 && out[5] == 22);
        assert(veh_build_status_update(out, sizeof(out), VEH_WANT_RANGE, &st) == 0);
    }
    {
        static const uint8_t start[] = { 0x00, 0x04, 0x00, 0x03, 0x00, 0x04, 0x00, 0x06 };
        static const uint8_t loc[] = { 0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x02, 0x00, 0x04, 0x00, 0x04 };
        assert(veh_parse_start_status(start, sizeof(start)) == (VEH_WANT_RANGE | VEH_WANT_WARNING));
        assert(veh_location_wants_speed(loc, sizeof(loc)) && !veh_location_wants_speed(loc, 8));
    }

    /* Identify components: group 20 (id, name, engine, display name) then group 21 (id, name, 3/4/6). */
    {
        uint8_t out[192];
        iap2_tlv_t t, in;
        n = veh_build_identify_components(out, sizeof(out), true, VEH_ENGINE_DIESEL);
        assert(iap2_find_tlv(out, n, 20, &t) && iap2_find_tlv(t.value, t.value_len, 2, &in) && in.value[0] == 1);
        assert(iap2_find_tlv(t.value, t.value_len, 6, &in) && !strcmp((const char*)in.value, "Audi"));
        assert(iap2_find_tlv(out, n, 21, &t));
        assert(iap2_find_tlv(t.value, t.value_len, 3, &in) && in.value_len == 0);
        assert(iap2_find_tlv(t.value, t.value_len, 4, &in) && iap2_find_tlv(t.value, t.value_len, 6, &in));
        n = veh_build_identify_components(out, sizeof(out), false, 0);
        assert(!iap2_find_tlv(out, n, 20, &t) && iap2_find_tlv(out, n, 21, &t) && t.len == n);
    }

    /* ---- module flow ---- */
    veh_test_set_clock(clock_stub);
    vehicle_module_def.on_init();
    assert(status_sub_sticky && status_sub_events == 1 && status_sub_last == 0);
    veh_test_set_config(true, true, VEH_ENGINE_GASOLINE);
    assert(cmd_handler);

    /* Identify: appended behind the stock TLVs in the grown buffer, header length follows. */
    {
        uint8_t ident[64] = { 0x40, 0x40, 0x00, 0x1C, 0x1D, 0x01,
                              0x00, 0x08, 0x00, 0x16, 0x00, 0x04, 0x00, 0x14,     /* 22 { VehicleSpeedData } */
                              0x00, 0x06, 0x00, 0x06, 0xA1, 0x01,                 /* 6 sent { 0xA101 } */
                              0x00, 0x08, 0x00, 0x07, 0xA1, 0x00, 0xA1, 0x02 };   /* 7 received { 0xA100, 0xA102 } */
        grow_src = ident;
        n = vehicle_module_def.on_identify(&ctx, ident, 28, 28);
        assert(n > 28 && big[2] == (uint8_t)(n >> 8) && big[3] == (uint8_t)n);
        assert(!memcmp(big, ident, 2) && !memcmp(big + 4, ident + 4, 24));
        { iap2_tlv_t t; assert(iap2_find_tlv(big + 6, n - 6, 20, &t) && iap2_find_tlv(big + 6, n - 6, 21, &t)); }
        /* Without 0xA102 in the received list iOS would reject component 21: nothing is added. */
        vehicle_module_def.on_state(&ctx, HOOK_EVENT_IDENTIFY_START, NULL);
        ident[3] = 0x1A; ident[21] = 0x06;
        assert(vehicle_module_def.on_identify(&ctx, ident, 26, sizeof(ident)) == 26);
    }

    /* VehicleStatus: nothing before the phone asks; on start the snapshot goes out at once. */
    sent_count = 0;
    cmd(1000, VEH_GEAR_DRIVE, 400, 200, false, 0x1F);
    assert(sent_count == 0);
    {
        static const uint8_t start[] = { 0x00, 0x04, 0x00, 0x03, 0x00, 0x04, 0x00, 0x04 };
        deliver(&ctx, MSG_DIR_INCOMING, 0xA100, start, sizeof(start));
    }
    assert(sent_count == 1 && sent_msg[0] == 0xA101 && sent_len[0] == 12);
    assert(status_sub_last == (VEH_WANT_RANGE | VEH_WANT_TEMP));
    now_ms += 200; cmd(1000, VEH_GEAR_DRIVE, 400, 203, false, 0x1F);   /* same rounded degrees */
    assert(sent_count == 1);
    now_ms += 200; cmd(1000, VEH_GEAR_DRIVE, 399, 203, false, 0x1F);   /* changed, < 1 s */
    assert(sent_count == 1);
    now_ms += 700; cmd(1000, VEH_GEAR_DRIVE, 399, 203, false, 0x1F);   /* 1.1 s after the first */
    assert(sent_count == 2 && sent_msg[1] == 0xA101 && sent_payload[1][5] == 0x8F);
    /* Below zero: -0.4 C is sent as 0, -0.6 C must count as a change to -1 (same rounding). */
    now_ms += 1100; cmd(1000, VEH_GEAR_DRIVE, 399, -4, false, 0x1F);
    assert(sent_count == 3 && sent_payload[2][10] == 0x00 && sent_payload[2][11] == 0x00);
    now_ms += 1100; cmd(1000, VEH_GEAR_DRIVE, 399, -6, false, 0x1F);
    assert(sent_count == 4 && sent_payload[3][10] == 0xFF && sent_payload[3][11] == 0xFF);
    deliver(&ctx, MSG_DIR_INCOMING, 0xA102, NULL, 0);
    assert(status_sub_last == 0);
    now_ms += 2000; cmd(1000, VEH_GEAR_DRIVE, 300, 203, false, 0x1F);
    assert(sent_count == 4);
    {
        static const uint8_t warn_only[] = { 0x00, 0x04, 0x00, 0x06 };
        deliver(&ctx, MSG_DIR_INCOMING, 0xA100, warn_only, sizeof(warn_only));
        assert(status_sub_last == VEH_WANT_WARNING);
        vehicle_module_def.on_state(&ctx, HOOK_EVENT_DISCONNECT, NULL);
        assert(status_sub_last == 0);
    }

    /* PASCD: only after the phone asks for VehicleSpeedData; 5 Hz in, one sentence per 0.8 s span. */
    {
        static const uint8_t loc[] = { 0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x04 };
        deliver(&ctx, MSG_DIR_INCOMING, 0xFFFA, loc, sizeof(loc));
    }
    sent_count = 0;
    for (i = 0; i < 5; i++) { now_ms += 200; cmd((uint16_t)(1389 + i), VEH_GEAR_DRIVE, 300, 203, false, 0x1F); }
    assert(sent_count == 1 && sent_msg[0] == 0xFFFB);
    {
        iap2_tlv_t t;
        const char* str;
        assert(iap2_find_tlv(sent_payload[0], sent_len[0], 0, &t));
        str = (const char*)t.value;
        assert(t.value[t.value_len - 1] == 0 && !strncmp(str, "$PASCD,", 7) && strstr(str, ",C,D,0,5,0.00,13.890,0.20,13.900,"));
        assert(strstr(str, ",0.80,13.930*"));
        /* Our own sentence echoed by the encoder is not stock's. */
        deliver(&ctx, MSG_DIR_OUTGOING, 0xFFFB, sent_payload[0], sent_len[0]);
    }
    for (i = 0; i < 5; i++) { now_ms += 200; cmd(0, VEH_GEAR_REVERSE, 300, 203, false, 0x1F); }
    assert(sent_count == 2);
    /* A gap drops the old samples instead of sending them late. */
    now_ms += 200; cmd(0, VEH_GEAR_DRIVE, 300, 203, false, 0x1F);
    now_ms += 5000; cmd(0, VEH_GEAR_DRIVE, 300, 203, false, 0x1F);
    assert(sent_count == 2);
    /* Stock PASCD seen -> ours stop. */
    {
        uint8_t p[64];
        size_t len = 0;
        static const char stock[] = "$PASCD,12.000,C,D,0,1,0.00,0.010*00";
        p[0] = 0; p[1] = (uint8_t)(4 + sizeof(stock)); p[2] = 0; p[3] = 0;
        memcpy(p + 4, stock, sizeof(stock)); len = 4 + sizeof(stock);
        deliver(&ctx, MSG_DIR_OUTGOING, 0xFFFB, p, len);
    }
    for (i = 0; i < 10; i++) { now_ms += 200; cmd(500, VEH_GEAR_DRIVE, 300, 203, false, 0x1F); }
    assert(sent_count == 2);

    /* A21 motion: calibrated HMI window means -> $PAGCD/$PAACD, only when enabled and
     * requested (0xFFFA params 5/6), at most one of each per second. */
    {
        static const uint8_t loc_motion[] = { 0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x05, 0x00, 0x04, 0x00, 0x06 };
        static const uint8_t loc_gyro[] = { 0x00, 0x04, 0x00, 0x05 };
        iap2_tlv_t t;
        uint32_t seq = 100;
        unsigned before;
        assert(veh_location_wants_motion(loc_motion, sizeof(loc_motion)) == (VEH_WANT_GYRO | VEH_WANT_ACCEL));
        assert(veh_location_wants_motion(loc_gyro, sizeof(loc_gyro)) == VEH_WANT_GYRO);
        deliver(&ctx, MSG_DIR_INCOMING, 0xFFFA, loc_motion, sizeof(loc_motion));
        /* switched off (iap2-motion.disabled): nothing */
        sent_count = 0;
        for (i = 0; i < 5; i++) { now_ms += 1000; batch(++seq, true, 5, 0.980665f, 1.96133f, -4.0f); veh_motion_tick(); }
        assert(sent_count == 0);
        veh_test_set_motion(true, NULL);
        /* requested, but not calibrated yet: nothing */
        deliver(&ctx, MSG_DIR_INCOMING, 0xFFFA, loc_motion, sizeof(loc_motion));
        for (i = 0; i < 5; i++) { now_ms += 1000; batch(++seq, false, 0, 0, 0, 0); veh_motion_tick(); }
        assert(sent_count == 0);
        /* calibrated: the first batch goes out at once, five 200 ms means */
        now_ms += 1000;
        batch(++seq, true, 5, 0.980665f, 1.96133f, -4.0f);
        batch(seq, true, 5, 0.980665f, 1.96133f, -4.0f);          /* same seq: nothing new */
        assert(sent_count == 2 && sent_msg[0] == 0xFFFB && sent_msg[1] == 0xFFFB);
        assert(iap2_find_tlv(sent_payload[0], sent_len[0], 0, &t) && t.value[t.value_len - 1] == 0);
        assert(!strncmp((const char*)t.value, "$PAGCD,", 7) && strstr((const char*)t.value, ",5,0.00,0.000,0.000,-4.000,0.20,"));
        assert(strstr((const char*)t.value, ",0.80,0.000,0.000,-4.000*"));
        assert(iap2_find_tlv(sent_payload[1], sent_len[1], 0, &t));
        assert(!strncmp((const char*)t.value, "$PAACD,", 7) && strstr((const char*)t.value, ",9.80665,5,0.00,0.1000,0.2000,1.0000,"));
        /* our motion sentences are not stock PASCD */
        deliver(&ctx, MSG_DIR_OUTGOING, 0xFFFB, sent_payload[0], sent_len[0]);
        /* rate limit: a batch 500 ms later waits for its slot, then goes out */
        sent_count = 0;
        now_ms += 500; batch(++seq, true, 5, 0.5f, 0.5f, 1.0f);
        assert(sent_count == 0);
        for (i = 0; i < 4; i++) { now_ms += 100; veh_motion_tick(); }
        assert(sent_count == 0);
        now_ms += 100; veh_motion_tick();
        assert(sent_count == 2);
        /* 30 s of batches every 400 ms (jittery HMI) with 100 ms polling: never above 1/s */
        before = pagcd_total;
        for (i = 0; i < 300; i++) {
            now_ms += 100;
            if (i % 4 == 0) batch(++seq, true, 2, 0.1f, 0.1f, 0.5f);
            veh_motion_tick();
            if (sent_count > 12) sent_count = 0;
        }
        assert(pagcd_total - before >= 25 && pagcd_total - before <= 31);
        /* implausible (yaw 500 deg/s) or out-of-order samples drop the batch; stale ones expire */
        for (i = 0; i < 30; i++) { now_ms += 100; veh_motion_tick(); }
        sent_count = 0;
        now_ms += 1000; batch(++seq, true, 5, 0.1f, 0.1f, 500.0f); veh_motion_tick();
        assert(sent_count == 0);
        {
            uint8_t b[VEH_MOTION_FILE_MAX];
            veh_motion_batch_t m;
            size_t len = pvm1(b, ++seq, true, 3, 0.1f, 0.1f, 1.0f);
            put32(b + 12 + 16, 900);                                  /* older than the first */
            assert(veh_parse_motion(b, len, &m));
            veh_on_motion_batch(&m);
            assert(sent_count == 0);
            assert(!veh_parse_motion(b, len - 1, &m));                /* size must match n */
            b[4] = 2; assert(!veh_parse_motion(b, len, &m));
        }
        /* a stop silences it */
        deliver(&ctx, MSG_DIR_INCOMING, 0xFFFC, NULL, 0);
        for (i = 0; i < 5; i++) { now_ms += 1000; batch(++seq, true, 5, 0.1f, 0.1f, 1.0f); veh_motion_tick(); }
        assert(sent_count == 0);
        /* gyro only */
        deliver(&ctx, MSG_DIR_INCOMING, 0xFFFA, loc_gyro, sizeof(loc_gyro));
        now_ms += 1000; batch(++seq, true, 5, 0.1f, 0.1f, 1.0f);
        assert(sent_count == 1 && iap2_find_tlv(sent_payload[0], sent_len[0], 0, &t) && !strncmp((const char*)t.value, "$PAGCD,", 7));
        /* CP_MOTION_SIGNS still flips axes; units are the HMI's (deg/s stays deg/s) */
        {
            pvd_motion_map_t m;
            assert(pvd_motion_map_parse("--+", NULL, NULL, &m));
            veh_test_set_motion(true, &m);
            deliver(&ctx, MSG_DIR_INCOMING, 0xFFFA, loc_motion, sizeof(loc_motion));
            sent_count = 0;
            now_ms += 1000; batch(++seq, true, 1, 0.980665f, 1.96133f, 5.73f);
            assert(sent_count == 2 && iap2_find_tlv(sent_payload[0], sent_len[0], 0, &t) && strstr((const char*)t.value, ",1,0.00,0.000,0.000,5.730*"));
            assert(iap2_find_tlv(sent_payload[1], sent_len[1], 0, &t) && strstr((const char*)t.value, ",1,0.00,-0.1000,-0.2000,1.0000*"));
        }
        vehicle_module_def.on_state(&ctx, HOOK_EVENT_DISCONNECT, NULL);
        sent_count = 0;
        for (i = 0; i < 5; i++) { now_ms += 1000; batch(++seq, true, 5, 0.1f, 0.1f, 1.0f); veh_motion_tick(); }
        assert(sent_count == 0);
        veh_test_set_motion(false, NULL);
    }

    /* A21: what the daemon's Identify offers (RFCOMM: no location; tunnel: speed + motion). */
    {
        static const uint8_t rfcomm[] = { 0x40, 0x40, 0x00, 0x0C, 0x1D, 0x01, 0x00, 0x06, 0x00, 0x06, 0xA1, 0x01 };
        static const uint8_t speed[] = { 0x40, 0x40, 0x00, 0x0E, 0x1D, 0x01,
                                         0x00, 0x08, 0x00, 0x16, 0x00, 0x04, 0x00, 0x14 };
        static const uint8_t nospeed[] = { 0x40, 0x40, 0x00, 0x0E, 0x1D, 0x01,
                                           0x00, 0x08, 0x00, 0x16, 0x00, 0x04, 0x00, 0x01 };
        static const uint8_t motion[] = { 0x40, 0x40, 0x00, 0x16, 0x1D, 0x01,
                                          0x00, 0x10, 0x00, 0x16, 0x00, 0x04, 0x00, 0x14,
                                          0x00, 0x04, 0x00, 0x15, 0x00, 0x04, 0x00, 0x16 };
        hook_identify_view_t v = { motion, sizeof(motion) };
        assert(veh_identify_location(rfcomm, sizeof(rfcomm)) == 0);
        assert(veh_identify_location(speed, sizeof(speed)) == 2);
        assert(veh_identify_location(nospeed, sizeof(nospeed)) == 1);
        assert(veh_identify_location(motion, sizeof(motion)) == (2 | 4 | 8));
        assert(veh_identify_location(motion, 5) == 0);
        vehicle_module_def.on_state(&ctx, HOOK_EVENT_IDENTIFY_REPLACED, &v);
        vehicle_module_def.on_state(&ctx, HOOK_EVENT_IDENTIFY_REPLACED, NULL);
    }

    /* Malformed input never crashes or overruns. */
    srand(11);
    for (i = 0; i < 100000; i++) {
        uint8_t buf[96], out[64];
        size_t len = (size_t)(rand() % sizeof(buf)), j;
        veh_cmd_t c;
        for (j = 0; j < len; j++) buf[j] = (uint8_t)rand();
        (void)veh_parse_start_status(buf, len);
        (void)veh_location_wants_speed(buf, len);
        (void)veh_location_wants_motion(buf, len);
        (void)veh_identify_location(buf, len);
        {
            veh_motion_batch_t m;
            if (len >= 4) memcpy(buf, "PVM1", 4);
            if (veh_parse_motion(buf, len, &m)) assert(m.n <= VEH_MOTION_MAX && len == 12 + 16 * m.n);
        }
        if (veh_parse_cmd(buf, len, &c)) assert(veh_build_status_update(out, sizeof(out), 7, &c) <= sizeof(out));
    }
    puts("vehicle_hook_test: R32 PASCD examples byte-exact, R29 VehicleStatus/Identify layouts, start/stop, 1 Hz limit, batching, gap, stock-PASCD fallback, undeclared messages, PAGCD/PAACD calibrated batches + 1/s limit, Identify location check, 100000 malformed inputs PASS");
    return 0;
}
