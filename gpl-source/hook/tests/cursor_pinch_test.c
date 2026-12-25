#define CURSOR_PINCH_TESTING 1
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../hook/touch_cursor/pinch.c"

/* Exercise in-place Eso_TouchScreen transducer-indexed 129-byte upgrade,
 * 5->10 byte single-touch promotion, pass-through for non-touchscreen HIDs,
 * and 2-contact pinch lifecycle (slot 0 = index 0, slot 1 = index 1). */
/* Fake 32-bit dio address space for the second-finger reader. */
#define SHARED 0x00200000u
#define ARRAY  0x00200010u
#define DATA   0x00200020u
#define EV0    0x00200040u
#define EV1    0x00200080u
static uint8_t fake_mem[0x100];
static uint32_t fake_code[6];
static int fake_us; /* dio code in the fake address space: 0 CN MU0815, 1 US MU1476, 2 ER MU1394, 3 MU0818 */
static void mem_set32(uint32_t a, uint32_t v) { memcpy(fake_mem + (a - SHARED), &v, 4); }
static void mem_set16(uint32_t a, uint16_t v) { memcpy(fake_mem + (a - SHARED), &v, 2); }
static uint32_t testing_rd32(uint32_t a) {
    static const uint32_t code_at[4][6] = {
        { 0x15b08c, 0x15b090, 0x15b0e8, 0x15b0ec, 0x15b100, 0x15b108 },
        { 0x15a264, 0x15a268, 0x15a2c0, 0x15a2c4, 0x15a2d8, 0x15a2e0 },
        { 0x15a27c, 0x15a280, 0x15a2d8, 0x15a2dc, 0x15a2f0, 0x15a2f8 },
        { 0x15ac0c, 0x15ac10, 0x15ac68, 0x15ac6c, 0x15ac80, 0x15ac88 } };
    for (int i = 0; i < 6; i++) if (a == code_at[fake_us][i]) return fake_code[i];
    for (int f = 0; f < 4; f++)
        for (int i = 0; i < 6; i++) if (f != fake_us && a == code_at[f][i]) return 0;
    assert(a >= SHARED && a + 4 <= SHARED + sizeof(fake_mem));
    uint32_t v; memcpy(&v, fake_mem + (a - SHARED), 4); return v;
}
static uint16_t testing_rd16(uint32_t a) {
    assert(a >= SHARED && a + 2 <= SHARED + sizeof(fake_mem));
    uint16_t v; memcpy(&v, fake_mem + (a - SHARED), 2); return v;
}
static void set_dio_code(int stock) {
    static const uint32_t words[6] = { 0xe2846e11, 0xebfede91, 0xe5903004, 0xe1d330b4, 0xe5903004, 0xe1d320b0 };
    memcpy(fake_code, words, sizeof(words));
    if (fake_us == 1) fake_code[1] = 0xebfee486;
    if (fake_us == 2) fake_code[1] = 0xebfee485;
    if (fake_us == 3) fake_code[1] = 0xebfedfb1;
    if (!stock) fake_code[1] = 0xebfede90;
    mem_set32(SHARED, 1); mem_set32(SHARED + 4, ARRAY);
    mem_set32(ARRAY, 2); mem_set32(ARRAY + 4, DATA);
    mem_set32(DATA, 1); mem_set32(DATA + 4, EV0); mem_set32(DATA + 8, 1); mem_set32(DATA + 12, EV1);
    mem_set16(EV0, 100); mem_set16(EV0 + 4, 17); mem_set16(EV1, 300); mem_set16(EV1 + 4, 200);
}

static int posts, retained, released, desc_sets, ready_publishes;
static uint32_t last_ready_token;
static uint8_t observed[16];
static size_t observed_len;
static void *observed_dev;

static int fake_touch_dev, fake_knob_dev;
static int fake_list_obj, fake_old_desc, fake_new_desc;

static ref mock_devices(int *err) { if (err) *err = 0; return &fake_list_obj; }
static long mock_count(ref a) { assert(a == &fake_list_obj); return 2; }
static ref mock_at(ref a, long i) {
    assert(a == &fake_list_obj);
    return i == 0 ? (ref)&fake_knob_dev : (ref)&fake_touch_dev;
}
static ref mock_string(ref alloc, const char *s, uint32_t enc) {
    (void)alloc; (void)enc;
    return (ref)s;
}
static ref mock_data(ref alloc, const uint8_t *b, long len) {
    (void)alloc;
    assert(len == 129);
    assert(b[0] == 0x05 && b[1] == 0x0d && b[2] == 0x09 && b[3] == 0x04);
    assert(b[12] == 0x09 && b[13] == 0x38); /* Transducer Index */
    assert(b[44] == 0x26 && b[45] == 0x1f && b[46] == 0x03); /* X max 799 kept */
    return &fake_new_desc;
}
/* Stock single-contact Eso_TouchScreen: X 0..799, Y 0..479 (54 bytes). */
static const uint8_t stock_desc[] = {
    0x05,0x0d, 0x09,0x04, 0xa1,0x01, 0x05,0x0d, 0x09,0x22, 0xa1,0x02,
    0x09,0x42, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x01, 0x81,0x02,
    0x75,0x07, 0x95,0x01, 0x81,0x03,
    0x05,0x01, 0x09,0x30, 0x15,0x00, 0x26,0x1f,0x03, 0x75,0x10, 0x95,0x01, 0x81,0x02,
    0x09,0x31, 0x26,0xdf,0x01, 0x81,0x02, 0xc0, 0xc0
};
static long mock_data_len(ref d) { return d == &fake_old_desc ? (long)sizeof(stock_desc) : 129; }
static const uint8_t *mock_data_ptr(ref d) { return d == &fake_old_desc ? stock_desc : NULL; }
static ref mock_copy(ref d, ref k, ref q, int *err) {
    (void)q; if (err) *err = 0;
    const char *ks = (const char *)k;
    if (strcmp(ks, "name") == 0) {
        return d == &fake_touch_dev ? (ref)"Eso_TouchScreen" : (ref)"Eso_Knob";
    }
    if (strcmp(ks, "hidDescriptor") == 0) {
        return &fake_old_desc;
    }
    return NULL;
}
static int mock_set(ref d, ref k, ref q, ref v) {
    (void)q;
    assert(d == &fake_touch_dev && strcmp((const char *)k, "hidDescriptor") == 0 && v == &fake_new_desc);
    desc_sets++;
    return 0;
}
static unsigned char mock_equal(ref a, ref b) {
    return strcmp((const char *)a, (const char *)b) == 0 ? 1 : 0;
}
static ref mock_retain(ref o) { if (o == &fake_touch_dev) retained++; return o; }
static void mock_release(ref o) { if (o == &fake_touch_dev) released++; }

static int post(ref d, const void *p, size_t size) {
    assert(size <= sizeof(observed));
    observed_dev = d;
    observed_len = size;
    memcpy(observed, p, size);
    posts++;
    return 0;
}

void bus_set_sticky(uint16_t t, bool s) { (void)t; (void)s; }
hook_result_t bus_on(uint16_t t, bus_handler_t h, void *c) { (void)t; (void)h; (void)c; return HOOK_OK; }
void bus_off(uint16_t t) { (void)t; }
hook_result_t bus_send(uint16_t t, uint8_t f, const uint8_t *p, uint32_t n) {
    assert(t == PINCH_READY && f == (BUS_FLAG_BINARY | BUS_FLAG_STICKY) && n == 4 && p);
    last_ready_token = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    ready_publishes++;
    return HOOK_OK;
}

int main(void) {
    api.devices    = mock_devices;
    api.count      = mock_count;
    api.at         = mock_at;
    api.string     = mock_string;
    api.data       = mock_data;
    api.data_len   = mock_data_len;
    api.data_ptr   = mock_data_ptr;
    api.copy       = mock_copy;
    api.set        = mock_set;
    api.post       = post;
    api.equal      = mock_equal;
    api.retain     = mock_retain;
    api.release    = mock_release;
    token = 0x01020303;
    ready = true;

    /* 1. Pre-SETUP /info #1 (session == NULL!) upgrades Eso_TouchScreen in-place to 129 B! */
    cursor_pinch_prepare(NULL);
    assert(device == &fake_touch_dev && g_upgraded_dev == &fake_touch_dev);
    assert(desc_sets == 1 && retained == 1 && released == 0);
    assert(token == 0x01020304 && last_ready_token == 0x01020304 && ready_publishes == 1);

    /* Calling prepare again with real session binds owner without re-upgrading descriptor. */
    int fake_session = 0;
    cursor_pinch_prepare(&fake_session);
    assert(desc_sets == 1 && owner == &fake_session && retained == 2 && released == 1);

    /* 2. Stock 5-byte single-touch report on Eso_TouchScreen is promoted to 10-byte transducer-indexed report. */
    uint8_t single_down[] = { 1, 100, 0, 17, 0 };
    uint8_t expect_down[] = { 0xC0, 100, 0, 17, 0, 0x01, 0, 0, 0, 0 };
    assert(cursor_pinch_intercept_post(&fake_touch_dev, single_down, 5, post) == 0);
    assert(posts == 1 && observed_dev == &fake_touch_dev && observed_len == 10 && memcmp(observed, expect_down, 10) == 0);

    uint8_t single_up[] = { 0, 100, 0, 17, 0 };
    uint8_t expect_up[] = { 0x00, 100, 0, 17, 0, 0x01, 0, 0, 0, 0 };
    assert(cursor_pinch_intercept_post(&fake_touch_dev, single_up, 5, post) == 0);
    assert(posts == 2 && observed_len == 10 && memcmp(observed, expect_up, 10) == 0);

    /* Non-touchscreen HID (Eso_Knob) passes straight through untouched. */
    uint8_t knob3[] = { 0x01, 0x00, 0xff };
    assert(cursor_pinch_intercept_post(&fake_knob_dev, knob3, 3, post) == 0);
    assert(posts == 3 && observed_dev == &fake_knob_dev && observed_len == 3 && memcmp(observed, knob3, 3) == 0);

    /* 3. Two-contact pinch press/move/heartbeat/watchdog/lift with distinct Transducer Indices (0 and 1). */
    uint8_t p[] = { 1,2,3,4,1, 100,0,17,0, 0xab,3,0x37,1 };
    uint8_t expected_pinch[] = { 0xC0,100,0,17,0, 0xC1,0xab,3,0x37,1 };
    command(0, 0, p, sizeof(p), NULL);
    command(0, BUS_FLAG_BINARY, p, sizeof(p) - 1, NULL);
    p[3] = 0; command(0, BUS_FLAG_BINARY, p, sizeof(p), NULL); p[3] = 4;
    p[4] = 2; command(0, BUS_FLAG_BINARY, p, sizeof(p), NULL);
    assert(posts == 3);
    p[4] = 1; command(0, BUS_FLAG_BINARY, p, sizeof(p), NULL);
    assert(held && posts == 4 && observed_dev == &fake_touch_dev && observed_len == 10
           && memcmp(observed, expected_pinch, 10) == 0);

    /* While 2-contact pinch is held, stray 5-byte single-touch report is suppressed. */
    assert(cursor_pinch_intercept_post(&fake_touch_dev, single_down, 5, post) == 0);
    assert(posts == 4);

    p[4] = 3; command(0, BUS_FLAG_BINARY, p, sizeof(p), NULL);
    assert(held && posts == 4);
    p[4] = 2; p[5] = 110; command(0, BUS_FLAG_BINARY, p, sizeof(p), NULL);
    assert(held && posts == 5 && observed[0] == 0xC0 && observed[1] == 110 && observed[5] == 0xC1);

    /* Watchdog timeout lifts pinch cleanly (index 0=0x00, index 1=0x01) and re-enables 5->10 promotion. */
    last_sample = now_ms() - 501;
    cursor_pinch_tick();
    assert(!held && posts == 6 && observed[0] == 0x00 && observed[5] == 0x01);
    assert(cursor_pinch_intercept_post(&fake_touch_dev, single_down, 5, post) == 0);
    assert(posts == 7 && observed_len == 10 && observed[0] == 0xC0 && observed[5] == 0x01);

    /* 4. Session teardown lifts active pinch but keeps Eso_TouchScreen 5->10 promotion active! */
    p[4] = 1; command(0, BUS_FLAG_BINARY, p, sizeof(p), NULL);
    assert(held && posts == 8);
    teardown(&fake_knob_dev, NULL, 0);
    teardown(&fake_session, &p, 0);
    assert(held);
    teardown(&fake_session, NULL, 0);
    assert(!held && posts == 9 && observed[0] == 0x00 && observed[5] == 0x01);
    assert(device == &fake_touch_dev && g_upgraded_dev == &fake_touch_dev && owner == NULL);
    assert(cursor_pinch_intercept_post(&fake_touch_dev, single_down, 5, post) == 0);
    assert(posts == 10 && observed_len == 10);

    /* 4b. A20 second finger: the dio fill captures finger 2 from the event array,
     *     the promoted 10-byte report carries it in slot 1. */
    {
        uint8_t rep[5];
        int before = posts;
        pinch_fill_report(rep, 1, 0x1234, 0x0567, 0, 0);
        uint8_t enc[] = { 1, 0x34, 0x12, 0x67, 0x05 }; /* libairplay 0x60a4c: five byte stores */
        assert(memcmp(rep, enc, 5) == 0);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0 && observed[5] == 0x01);
        set_dio_code(1);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN);
        assert(memcmp(rep, single_down, 5) == 0 && dio_layout == 1);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0);
        uint8_t expect_two[] = { 0xC0, 100, 0, 17, 0, 0xC1, 44, 1, 200, 0 };
        assert(posts == before + 2 && observed_len == 10 && memcmp(observed, expect_two, 10) == 0);
        /* The capture is used once: a repeated report without a fill lifts finger 2. */
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0);
        assert(observed[5] == 0x01 && observed[6] == 0);
        /* Wrong caller, element 0 mismatch, count 1, out-of-range finger, no array: one finger. */
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN + 4);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0 && observed[5] == 0x01);
        pinch_fill_report(rep, 1, 101, 17, SHARED, DIO_FILL_RETURN);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0 && observed[5] == 0x01);
        mem_set32(ARRAY, 1);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0 && observed[5] == 0x01);
        mem_set32(ARRAY, 2); mem_set16(EV1, 800);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0 && observed[5] == 0x01);
        mem_set16(EV1, 300);
        pinch_fill_report(rep, 1, 100, 17, 0, DIO_FILL_RETURN);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0 && observed[5] == 0x01);
        /* Lift: touching=0 lifts both slots. */
        pinch_fill_report(rep, 0, 100, 17, SHARED, DIO_FILL_RETURN);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0 && observed[0] == 0 && observed[5] == 0x01);
        /* Different dio code: checked once, then one finger only. */
        dio_layout = 0; set_dio_code(0);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN);
        assert(dio_layout == -1);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0 && observed[5] == 0x01);
        /* US MU1476 dio: its own call site gives finger 2; the CN return address
         * on US code (and the US one on CN code) keeps one finger. */
        dio_layout = 0; fake_us = 1; set_dio_code(1);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN);
        assert(dio_layout == -1);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0 && observed[5] == 0x01);
        dio_layout = 0;
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN_US);
        assert(dio_layout == 1);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0);
        assert(observed_len == 10 && memcmp(observed, expect_two, 10) == 0);
        dio_layout = 0; set_dio_code(0);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN_US);
        assert(dio_layout == -1);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0 && observed[5] == 0x01);
        dio_layout = 0; fake_us = 0; set_dio_code(1);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN_US);
        assert(dio_layout == -1);
#ifdef DIO_FILL_RETURN_ER /* the shipped hook has no ER site (see pinch.c) */
        /* ER MU1394 dio: its own site gives finger 2; the US site on ER code,
         * the ER site on US code, and a changed ER BL keep one finger. */
        dio_layout = 0; fake_us = 2; set_dio_code(1);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN_US);
        assert(dio_layout == -1);
        dio_layout = 0;
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN_ER);
        assert(dio_layout == 1);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0);
        assert(observed_len == 10 && memcmp(observed, expect_two, 10) == 0);
        dio_layout = 0; set_dio_code(0);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN_ER);
        assert(dio_layout == -1);
        dio_layout = 0; fake_us = 1; set_dio_code(1);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN_ER);
        assert(dio_layout == -1);
#endif
        /* MU0818 dio (MU0815 code 0x480 lower): its own site gives finger 2;
         * the MU0815 site on MU0818 code and a changed BL keep one finger. */
        dio_layout = 0; fake_us = 3; set_dio_code(1);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN);
        assert(dio_layout == -1);
        dio_layout = 0;
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN_MU0818);
        assert(dio_layout == 1);
        assert(cursor_pinch_intercept_post(&fake_touch_dev, rep, 5, post) == 0);
        assert(observed_len == 10 && memcmp(observed, expect_two, 10) == 0);
        dio_layout = 0; set_dio_code(0);
        pinch_fill_report(rep, 1, 100, 17, SHARED, DIO_FILL_RETURN_MU0818);
        assert(dio_layout == -1);
        fake_us = 0;
    }

    /* 5. Module shutdown clears upgraded hook and releases retained ref. */
    shutdown_module();
    assert(!device && !g_upgraded_dev && retained == released && released == 2 && last_ready_token == 0);
    puts("Pinch HID PASS (129B transducer-indexed Eso_TouchScreen upgrade on /info #1, 5->10 promotion, 2-contact pinch, dio second finger CN+US+MU0818, ER only when pinch.c has its site)");
    return 0;
}
