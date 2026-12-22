/* A21 HMI -> hook acceptance: PVM1 files written by Pcm4acVehicleDataTest (the
 * HMI's Pcm4acVehicleMotion.encode) must parse in the hook's own reader and turn
 * into $PAGCD/$PAACD through veh_on_motion_batch, the code the car runs.
 * The framework stubs are copied from the hook's tests/vehicle_hook_test.c.
 * Build: cc -std=c99 -D_POSIX_C_SOURCE=200809L -DENABLE_LOGGING=0 -DVEHICLE_HOOK_TESTING -Ihook
 *        test_pvm1_accept.c hook/vehicle/vehicle_hook.c hook/vehicle/pcm4_vdata.c hook/framework/iap2_protocol.c
 * Run:   ./a.out FILE... */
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


static void deliver(hook_context_t* ctx, msg_direction_t dir, uint16_t id, const uint8_t* p, size_t n) {
    iap2_frame_t f;
    memset(&f, 0, sizeof(f));
    f.msgid = id; f.payload = n ? p : NULL; f.payload_len = n;
    ctx->direction = dir;
    (void)vehicle_module_def.on_message(ctx, &f);
}

int main(int argc, char** argv) {
    static const uint8_t loc_motion[] = { 0x00, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x05, 0x00, 0x04, 0x00, 0x06 };
    hook_context_t ctx;
    int i;
    (void)big; (void)grow_src; (void)status_sub_sticky; (void)status_sub_last; (void)status_sub_events;
    memset(&ctx, 0, sizeof(ctx));
    veh_test_set_clock(clock_stub);
    veh_test_set_config(true, true, VEH_ENGINE_GASOLINE);
    veh_test_set_motion(true, NULL);
    deliver(&ctx, MSG_DIR_INCOMING, 0xFFFA, loc_motion, sizeof(loc_motion));
    for (i = 1; i < argc; i++) {
        uint8_t b[VEH_MOTION_FILE_MAX + 1];
        veh_motion_batch_t m;
        iap2_tlv_t t;
        FILE* f = fopen(argv[i], "rb");
        size_t n;
        assert(f);
        n = fread(b, 1, sizeof(b), f);
        fclose(f);
        assert(n <= VEH_MOTION_FILE_MAX);
        assert(veh_parse_motion(b, n, &m) && m.calibrated && m.n > 0);
        now_ms += 5000;
        sent_count = 0;
        veh_on_motion_batch(&m);
        veh_motion_tick();
        assert(sent_count == 2 && sent_msg[0] == 0xFFFB && sent_msg[1] == 0xFFFB);
        assert(iap2_find_tlv(sent_payload[0], sent_len[0], 0, &t) && !strncmp((const char*)t.value, "$PAGCD,", 7));
        printf("%s: n=%u seq=%u %s\n", argv[i], (unsigned)m.n, (unsigned)m.seq, (const char*)t.value);
        assert(iap2_find_tlv(sent_payload[1], sent_len[1], 0, &t) && !strncmp((const char*)t.value, "$PAACD,", 7));
        printf("%s: %s\n", argv[i], (const char*)t.value);
    }
    printf("pvm1 accept: ok (%d files)\n", argc - 1);
    return 0;
}
