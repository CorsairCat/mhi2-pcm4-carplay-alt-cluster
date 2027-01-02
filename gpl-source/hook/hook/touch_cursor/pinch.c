/* Upgrade MU1316's stock single-contact Eso_TouchScreen HID in-place to a
 * 2-contact transducer-indexed multitouch descriptor (129 bytes, 10-byte
 * reports — Apple Virtualization.framework / iOS IOHIDDigitizer layout).
 *
 * Why transducer-indexed (Usage 0x38 + In Range 0x32 + Touch 0x33) instead of
 * stock libairplay's HIDMultiTouchScreenCreateDescriptor (117 bytes):
 *  - Verified live against iOS 26.6.2 backboardd: stock 117-byte descriptor
 *    omits Transducer Index (0x38), so iOS maps BOTH finger slots to
 *    pathIndex=0 ("range-in for pathIndex with existing contact -- using
 *    existing: pathIndex: 0") and never recognizes a 2-finger pinch.
 *  - Adding 6-bit Transducer Index (0x38) + 1-bit In Range (0x32) + 1-bit
 *    Touch (0x33) keeps each finger slot at 5 bytes (10 bytes total for 2
 *    contacts):
 *      slot 0: byte 0 = 0xC0 (index=0, inRange=1, touch=1) or 0x00 (lifted)
 *      slot 1: byte 5 = 0xC1 (index=1, inRange=1, touch=1) or 0x01 (lifted)
 *  - Upgrading Eso_TouchScreen's hidDescriptor in-place on the very first
 *    /info (even when session is NULL) keeps native uuid, displayUUID,
 *    countryCode, productID, vendorID, and HIDBrowser wiring intact.
 *  - Stock 5-byte single-contact reports from dio_manager are transparently
 *    promoted to 10-byte transducer-indexed reports in HIDDevicePostReport;
 *    2-contact pinch reports post directly to the same Eso_TouchScreen handle. */
#include "pinch.h"
#include "../framework/bus.h"
#include "../framework/logging.h"

DEFINE_LOG_MODULE(PAD);

#define PINCH_READY 0x0042
#define PINCH_INPUT 0x011c

#define FINGER_FLAG_ACTIVE 0xC0u /* bit 6 = In Range (0x32), bit 7 = Touch (0x33) */

#define TOUCH_FINGER_DESC \
    0x05, 0x0d,             /*   Usage Page (Digitizer) */ \
    0x09, 0x22,             /*   Usage (Finger) */ \
    0xa1, 0x02,             /*   Collection (Logical) */ \
    0x09, 0x38,             /*     Usage (Transducer Index) */ \
    0x15, 0x00,             /*     Logical Minimum (0) */ \
    0x25, 0x3f,             /*     Logical Maximum (63) */ \
    0x75, 0x06,             /*     Report Size (6) */ \
    0x95, 0x01,             /*     Report Count (1) */ \
    0x81, 0x02,             /*     Input (Data, Var, Abs) */ \
    0x09, 0x32,             /*     Usage (In Range) */ \
    0x09, 0x33,             /*     Usage (Touch) */ \
    0x15, 0x00,             /*     Logical Minimum (0) */ \
    0x25, 0x01,             /*     Logical Maximum (1) */ \
    0x75, 0x01,             /*     Report Size (1) */ \
    0x95, 0x02,             /*     Report Count (2) */ \
    0x81, 0x02,             /*     Input (Data, Var, Abs) */ \
    0x05, 0x01,             /*     Usage Page (Generic Desktop) */ \
    0x09, 0x30,             /*     Usage (X) */ \
    0x15, 0x00,             /*     Logical Minimum (0) */ \
    0x26, 0xff, 0x03,       /*     Logical Maximum (1023) */ \
    0x75, 0x10,             /*     Report Size (16) */ \
    0x95, 0x01,             /*     Report Count (1) */ \
    0x81, 0x02,             /*     Input (Data, Var, Abs) */ \
    0x09, 0x31,             /*     Usage (Y) */ \
    0x15, 0x00,             /*     Logical Minimum (0) */ \
    0x26, 0xdf, 0x01,       /*     Logical Maximum (479) */ \
    0x75, 0x10,             /*     Report Size (16) */ \
    0x95, 0x01,             /*     Report Count (1) */ \
    0x81, 0x02,             /*     Input (Data, Var, Abs) */ \
    0xc0                    /*   End Collection */

static const uint8_t k_multitouch_descriptor[129] = {
    0x05, 0x0d,             /* Usage Page (Digitizer) */
    0x09, 0x04,             /* Usage (Touch Screen) */
    0xa1, 0x01,             /* Collection (Application) */
    TOUCH_FINGER_DESC,
    TOUCH_FINGER_DESC,
    0xc0                    /* End Collection */
};

typedef void *ref;
static struct {
    ref (*devices)(int *);
    long (*count)(ref);
    ref (*at)(ref,long);
    ref (*string)(ref,const char *,uint32_t);
    ref (*data)(ref,const uint8_t *,long);
    long (*data_len)(ref);
    const uint8_t *(*data_ptr)(ref);
    ref (*copy)(ref,ref,ref,int *);
    int (*set)(ref,ref,ref,ref);
    int (*post)(ref,const void *,size_t);
    unsigned char (*equal)(ref,ref);
    ref (*retain)(ref);
    void (*release)(ref);
} api;

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static ref device, owner;
static void *g_upgraded_dev;
static void *library;
static uint32_t token;
static uint64_t last_sample;
static uint8_t last_report[10];
static uint32_t pinch_frames;
static bool ready, held;
static uint32_t axis_x_max, axis_y_max; /* stock Eso_TouchScreen ranges, 0 until upgraded */

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void publish(void) {
    uint32_t value = device ? token : 0;
    uint8_t p[] = {value >> 24, value >> 16, value >> 8, value};
    bus_send(PINCH_READY, BUS_FLAG_BINARY | BUS_FLAG_STICKY, p, sizeof(p));
}

static void lift(void) {
    if (held && device) {
        last_report[0] = 0x00u; /* index 0, out-of-range, lifted */
        last_report[5] = 0x01u; /* index 1, out-of-range, lifted */
        api.post(device,last_report,sizeof(last_report));
        LOG_INFO(LOG_MODULE, "pinch lift frames=%u", (unsigned)pinch_frames);
    }
    held = false;
    pinch_frames = 0;
}

static ref key(const char *name) { return api.string(NULL,name,0x08000100); }

static ref property(ref d,const char *name) {
    ref k = key(name);
    if (!k) return NULL;
    ref value = api.copy(d,k,NULL,NULL);
    api.release(k);
    return value;
}

static bool set_property(ref d,const char *name,ref value) {
    ref k = key(name);
    bool ok = k && value && api.set(d,k,NULL,value) == 0;
    if (k) api.release(k);
    return ok;
}

/* Locate stock Eso_TouchScreen in libairplay's registered HID list.
 * Caller releases the returned ref if non-NULL. */
static ref find_touchscreen(void) {
    ref list = api.devices(NULL), name = key("Eso_TouchScreen"), target = NULL;
    if (list && name) {
        long i, count = api.count(list);
        for (i = 0; i < count && !target; i++) {
            ref d = api.at(list,i);
            ref found = property(d,"name");
            if (found && api.equal(found,name)) {
                target = d;
                api.retain(target);
            }
            if (found) api.release(found);
        }
    }
    if (list) api.release(list);
    if (name) api.release(name);
    return target;
}

/* Logical Maximum of Generic Desktop X (0x30) and Y (0x31) in a HID report
 * descriptor. The stock reports keep the stock coordinate scale, so the
 * upgraded descriptor must declare the same ranges: Audi's 1023 x 479 made
 * the phone stretch PCM4 touches sideways. 0 when absent or ambiguous. */
static void stock_axis_ranges(const uint8_t *desc, long len, uint32_t *x_max, uint32_t *y_max) {
    uint32_t usages[8], page = 0;
    unsigned pending = 0;
    *x_max = *y_max = 0;
    for (long i = 0; i < len;) {
        uint8_t prefix = desc[i];
        if (prefix == 0xfe) return; /* long items never appear in touch descriptors */
        unsigned size = prefix & 3u;
        if (size == 3u) size = 4u;
        if (i + 1 + (long)size > len) return;
        uint32_t value = 0;
        for (unsigned b = 0; b < size; ++b) value |= (uint32_t)desc[i + 1 + b] << (8 * b);
        switch (prefix & 0xfcu) {
        case 0x04: page = value; break;                       /* Usage Page */
        case 0x08: if (pending < 8) usages[pending++] = size == 4 ? value : (page << 16) | value; break;
        case 0x24:                                            /* Logical Maximum */
            for (unsigned u = 0; u < pending; ++u) {
                if (usages[u] == 0x00010030u) *x_max = value;
                if (usages[u] == 0x00010031u) *y_max = value;
            }
            break;
        case 0x80: case 0x90: case 0xb0: case 0xa0: case 0xc0: pending = 0; break; /* main items */
        }
        i += 1 + (long)size;
    }
}

/* Patch the 16-bit Logical Maximum that follows Usage (X|Y), Logical Minimum (0). */
static unsigned set_axis_max(uint8_t *desc, size_t len, uint8_t usage, uint32_t max) {
    unsigned patched = 0;
    for (size_t i = 0; i + 6 < len; ++i) {
        if (desc[i] == 0x09 && desc[i + 1] == usage && desc[i + 2] == 0x15 && desc[i + 3] == 0x00 &&
            desc[i + 4] == 0x26) {
            desc[i + 5] = (uint8_t)max;
            desc[i + 6] = (uint8_t)(max >> 8);
            ++patched;
        }
    }
    return patched;
}

static bool upgrade_touchscreen_descriptor(ref d, long *old_len_out, size_t *new_len_out) {
    long old_len = -1;
    uint32_t x_max = 0, y_max = 0;
    ref old_desc = property(d, "hidDescriptor");
    if (old_desc) {
        if (api.data_len) old_len = api.data_len(old_desc);
        const uint8_t *bytes = api.data_ptr ? api.data_ptr(old_desc) : NULL;
        if (bytes && old_len > 0 && old_len <= 1024) stock_axis_ranges(bytes, old_len, &x_max, &y_max);
        api.release(old_desc);
    }
    if (old_len_out) *old_len_out = old_len;
    /* Without the stock ranges keep the stock single-contact descriptor:
     * correct touch matters more than two-finger pinch. */
    if (!x_max || !y_max || x_max > 0x7fffu || y_max > 0x7fffu) {
        LOG_WARN(LOG_MODULE, "Eso_TouchScreen ranges unreadable (x=%u y=%u, %ld B); keeping stock descriptor",
                 (unsigned)x_max, (unsigned)y_max, old_len);
        return false;
    }
    uint8_t descriptor[sizeof(k_multitouch_descriptor)];
    memcpy(descriptor, k_multitouch_descriptor, sizeof(descriptor));
    if (set_axis_max(descriptor, sizeof(descriptor), 0x30, x_max) != 2 ||
        set_axis_max(descriptor, sizeof(descriptor), 0x31, y_max) != 2) return false;
    /* WARN: the car's evidence log hides INFO, and these lines prove the upgrade. */
    LOG_WARN(LOG_MODULE, "Eso_TouchScreen stock ranges x=0..%u y=0..%u kept in multitouch descriptor",
             (unsigned)x_max, (unsigned)y_max);
    ref data = api.data(NULL, descriptor, (long)sizeof(descriptor));
    if (!data) return false;
    bool ok = set_property(d,"hidDescriptor",data);
    api.release(data);
    if (ok) {
        __atomic_store_n(&axis_x_max, x_max, __ATOMIC_RELEASE);
        __atomic_store_n(&axis_y_max, y_max, __ATOMIC_RELEASE);
    }
    if (ok && new_len_out) *new_len_out = sizeof(k_multitouch_descriptor);
    return ok;
}

void cursor_pinch_prepare(void *session) {
    pthread_mutex_lock(&mutex);
    if (!ready) {
        pthread_mutex_unlock(&mutex);
        return;
    }
    ref eso = find_touchscreen();
    if (!eso) {
        pthread_mutex_unlock(&mutex);
        return;
    }
    if (eso != device) {
        long old_len = -1;
        size_t new_len = 0;
        if (upgrade_touchscreen_descriptor(eso, &old_len, &new_len)) {
            lift();
            if (device) api.release(device);
            device = eso;
            eso = NULL; /* ownership transferred */
            __atomic_store_n(&g_upgraded_dev, device, __ATOMIC_RELEASE);
            if (session) owner = session;
            if (!++token) ++token;
            LOG_WARN(LOG_MODULE, "upgraded Eso_TouchScreen (%p) to 2-contact multitouch (%ld -> %zu B)",
                     device, old_len, new_len);
            publish();
        } else {
            LOG_WARN(LOG_MODULE, "failed to upgrade Eso_TouchScreen (%p) descriptor", eso);
        }
    } else if (session && owner != session) {
        owner = session;
    }
    if (eso) api.release(eso);
    pthread_mutex_unlock(&mutex);
}

static void put_le16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)(v >> 8); }

/* ---- Second finger from the PCM touchscreen (A20) ------------------------
 * The HMI sends both fingers (DSICarplay.postTouchEvent with two TouchEvents),
 * but stock dio_manager's sendTouchScreenHIDReport fills the single-contact
 * report from element 0 only, so the upgraded descriptor's slot 1 stayed
 * lifted and the phone never saw a two-finger gesture (A18).
 *
 * CN K0816 dio_manager (non-PIE, base 0x100000):
 *   0x15b08c add r6,r4,#272            e2846e11
 *   0x15b090 bl  HIDSingleTouchScreenFillReport (PLT 0x112adc)   ebfede91
 *   0x15b094 return address
 *   r8 = SharedPtr<CIPtrArray<TouchEvent>>*: [r8] storage, [r8+4] array;
 *   array = {count, SharedPtr<TouchEvent> data[]}: element i at data+8i,
 *   TouchEvent* at +4; TouchEvent x u16 at +0, y u16 at +4
 *   (element 0 read at 0x15b0f4..0x15b108 and 0x15b0dc..0x15b0ec).
 * US K5186_1 / MU1476 dio_manager (0d81a218, sendTouchScreenHIDReport at
 * 0x15a0c0, all 140 words equal to CN 0x15aee8 apart from branch targets):
 *   0x15a264 add r6,r4,#272            e2846e11
 *   0x15a268 bl  HIDSingleTouchScreenFillReport (PLT 0x113488)   ebfee486
 *   0x15a26c return address; element 0 read at 0x15a2cc..0x15a2e0 and
 *   0x15a2b4..0x15a2c4 (US libairplay 0x60b5c has the same five stores).
 * ER MU1394 / MU1101 / MU1302 / CN POG24 MU1102 dio_manager
 * (sendTouchScreenHIDReport at US + 0x18, branch targets apart); the call
 * goes to its own HIDSingleTouchScreenFillReport PLT 0x11349c:
 *   0x15a27c add r6,r4,#272            e2846e11
 *   0x15a280 bl  HIDSingleTouchScreenFillReport   ebfee485
 *   0x15a284 return address; element 0 read at US + 0x18.
 * The PLT has a canonical address (dynsym st_value 0x112adc), so a pointer to
 * the real function would be dio's own stub and recurse into this one. The
 * stock body is five byte stores (libairplay 0x60a4c) and is reproduced here.
 * The trampoline passes r8 and the caller's return address. The second finger
 * is used only when the return address and code words match and element 0
 * equals the x/y the stock code passed; anything else keeps one finger. */
#define DIO_FILL_RETURN 0x0015b094u    /* CN MU0815 */
#define DIO_FILL_RETURN_US 0x0015a26cu /* US MU1476 */
#define DIO_FILL_RETURN_MU0818 0x0015ac14u /* MU0818: MU0815 code 0x480 lower, same PLT 0x112adc */
#define DIO_FILL_RETURN_ER 0x0015a284u /* ER MU1394 / MU1101 / MU1302 / CN POG24 MU1102 */
#define SECOND_RING 8
#define SECOND_MAX_AGE_MS 250u

static pthread_mutex_t second_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct { uint8_t report[5]; uint16_t x, y; uint64_t ms; bool used; } second_ring[SECOND_RING];
static unsigned second_head;
static int dio_layout; /* 0 unchecked, 1 matches, -1 differs */
static bool second_active;
static uint32_t second_frames;


#ifdef CURSOR_PINCH_TESTING
/* The test maps dio's 32-bit addresses onto host memory. */
static uint32_t testing_rd32(uint32_t addr);
static uint16_t testing_rd16(uint32_t addr);
#define rd32 testing_rd32
#define rd16 testing_rd16
#else
static uint32_t rd32(uint32_t addr) { return *(const volatile uint32_t *)(uintptr_t)addr; }
static uint16_t rd16(uint32_t addr) { return *(const volatile uint16_t *)(uintptr_t)addr; }
#endif

static bool plausible_ptr(uint32_t p) { return p >= 0x1000u && !(p & 3u); }

/* One verified call site per firmware: return address, then the words at
 * return-8, return-4 and the four element-0 loads. */
static const struct { uint32_t ret, add, bl, at[4], word[4]; } dio_sites[] = {
    { DIO_FILL_RETURN, 0xe2846e11u, 0xebfede91u,
      { 0x0015b0e8u, 0x0015b0ecu, 0x0015b100u, 0x0015b108u },
      { 0xe5903004u, 0xe1d330b4u, 0xe5903004u, 0xe1d320b0u } },
    { DIO_FILL_RETURN_MU0818, 0xe2846e11u, 0xebfedfb1u,
      { 0x0015ac68u, 0x0015ac6cu, 0x0015ac80u, 0x0015ac88u },
      { 0xe5903004u, 0xe1d330b4u, 0xe5903004u, 0xe1d320b0u } },
    { DIO_FILL_RETURN_US, 0xe2846e11u, 0xebfee486u,
      { 0x0015a2c0u, 0x0015a2c4u, 0x0015a2d8u, 0x0015a2e0u },
      { 0xe5903004u, 0xe1d330b4u, 0xe5903004u, 0xe1d320b0u } },
    { DIO_FILL_RETURN_ER, 0xe2846e11u, 0xebfee485u,
      { 0x0015a2d8u, 0x0015a2dcu, 0x0015a2f0u, 0x0015a2f8u },
      { 0xe5903004u, 0xe1d330b4u, 0xe5903004u, 0xe1d320b0u } },
};
#define DIO_SITES (sizeof(dio_sites) / sizeof(dio_sites[0]))

/* Index of the known call site for this return address, or -1. */
static int dio_site(uint32_t caller) {
    for (unsigned i = 0; i < DIO_SITES; i++)
        if (dio_sites[i].ret == caller) return (int)i;
    return -1;
}

static bool dio_code_matches(int site) {
    if (site < 0) return false;
    if (rd32(dio_sites[site].ret - 8u) != dio_sites[site].add || rd32(dio_sites[site].ret - 4u) != dio_sites[site].bl)
        return false;
    for (unsigned i = 0; i < 4; i++)
        if (rd32(dio_sites[site].at[i]) != dio_sites[site].word[i]) return false;
    return true;
}

/* Reads finger 2 of the event array at r8; false keeps one finger. */
static bool second_finger(uint32_t shared, unsigned x, unsigned y, uint16_t *x2, uint16_t *y2) {
    if (!plausible_ptr(shared) || !rd32(shared)) return false;
    uint32_t array = rd32(shared + 4u);
    if (!plausible_ptr(array)) return false;
    uint32_t count = rd32(array), data = rd32(array + 4u);
    if (count < 2u || count > 10u || !plausible_ptr(data)) return false;
    uint32_t e0 = rd32(data + 4u), e1 = rd32(data + 12u);
    if (!rd32(data) || !plausible_ptr(e0) || !rd32(data + 8u) || !plausible_ptr(e1)) return false;
    uint32_t gap = e1 > e0 ? e1 - e0 : e0 - e1;
    if (gap > 0x100000u || rd16(e0) != (uint16_t)x || rd16(e0 + 4u) != (uint16_t)y) return false;
    uint32_t xm = __atomic_load_n(&axis_x_max, __ATOMIC_ACQUIRE), ym = __atomic_load_n(&axis_y_max, __ATOMIC_ACQUIRE);
    uint16_t fx = rd16(e1), fy = rd16(e1 + 4u);
    if (!xm || !ym || fx > xm || fy > ym) return false;
    *x2 = fx;
    *y2 = fy;
    return true;
}

__attribute__((visibility("hidden"), used, noinline))
void *pinch_fill_report(uint8_t *report, unsigned touching, unsigned x, unsigned y,
                        uint32_t events, uint32_t caller) {
    report[0] = (uint8_t)touching;
    report[1] = (uint8_t)x; report[2] = (uint8_t)(x >> 8);
    report[3] = (uint8_t)y; report[4] = (uint8_t)(y >> 8);
    int site = dio_site(caller);
    if (site < 0 || !touching || !__atomic_load_n(&g_upgraded_dev, __ATOMIC_ACQUIRE)) return report;
    pthread_mutex_lock(&second_mutex);
    if (!dio_layout) {
        dio_layout = dio_code_matches(site) ? 1 : -1;
        if (dio_layout > 0) LOG_WARN(LOG_MODULE, "two-finger touch: dio_manager touch report layout matches");
        else LOG_WARN(LOG_MODULE, "two-finger touch: dio_manager code differs; one finger only");
    }
    uint16_t x2, y2;
    if (dio_layout > 0 && second_finger(events, x, y, &x2, &y2)) {
        unsigned i = second_head++ % SECOND_RING;
        memcpy(second_ring[i].report, report, 5);
        second_ring[i].x = x2;
        second_ring[i].y = y2;
        second_ring[i].ms = now_ms();
        second_ring[i].used = false;
    }
    pthread_mutex_unlock(&second_mutex);
    return report;
}

/* Fills slot 1 of a promoted report when the matching fill saw a second finger. */
static void add_second_finger(const uint8_t *in, uint8_t *buf) {
    bool found = false;
    pthread_mutex_lock(&second_mutex);
    uint64_t now = now_ms();
    for (unsigned n = 0; in && n < SECOND_RING && !found; n++) {
        unsigned i = (second_head - 1u - n) % SECOND_RING;
        if (second_ring[i].used || now - second_ring[i].ms > SECOND_MAX_AGE_MS ||
            memcmp(second_ring[i].report, in, 5) != 0) continue;
        second_ring[i].used = true;
        buf[5] = (uint8_t)(FINGER_FLAG_ACTIVE | 1u);
        put_le16(buf + 6, second_ring[i].x);
        put_le16(buf + 8, second_ring[i].y);
        found = true;
    }
    if (found && !second_active) LOG_WARN(LOG_MODULE, "two-finger touch started");
    if (!found && second_active) LOG_WARN(LOG_MODULE, "two-finger touch ended after %u reports", (unsigned)second_frames);
    if (found) second_frames = second_active ? second_frames + 1u : 1u;
    second_active = found;
    pthread_mutex_unlock(&second_mutex);
}

#if !ENABLE_STATE_TRACE && !defined(CURSOR_PINCH_TESTING) && defined(__arm__)
/* Exported over libairplay's HIDSingleTouchScreenFillReport(report, touching, x, y). */
__asm__(
    ".text\n"
    ".align 2\n"
    ".arm\n"
    ".global HIDSingleTouchScreenFillReport\n"
    ".type HIDSingleTouchScreenFillReport, %function\n"
    "HIDSingleTouchScreenFillReport:\n"
    "    push {r4, lr}\n"
    "    sub sp, sp, #8\n"
    "    str r8, [sp]\n"           /* arg 5: the event array */
    "    str lr, [sp, #4]\n"       /* arg 6: the caller */
    "    bl pinch_fill_report\n"
    "    add sp, sp, #8\n"
    "    pop {r4, pc}\n"
    ".size HIDSingleTouchScreenFillReport, .-HIDSingleTouchScreenFillReport\n"
#ifdef __thumb__
    ".thumb\n"
#endif
);
#endif

int cursor_pinch_intercept_post(void *hid_device, const void *report, size_t report_len,
                                cursor_pinch_hid_post_fn real_post) {
    if (!real_post) return -1;
    void *target = __atomic_load_n(&g_upgraded_dev, __ATOMIC_ACQUIRE);
    if (!target || hid_device != target) {
        return real_post(hid_device, report, report_len);
    }
    if (report_len == 5u && report) {
        pthread_mutex_lock(&mutex);
        bool active_pinch = held;
        pthread_mutex_unlock(&mutex);
        if (active_pinch) return 0;
        const uint8_t *in = (const uint8_t *)report;
        uint8_t buf[10];
        /* Slot 0 = transducer index 0 (InRange|Touch when stock tip bit is set).
         * Slot 1 = transducer index 1 (out-of-range, lifted). */
        buf[0] = (in[0] & 1u) ? (uint8_t)(FINGER_FLAG_ACTIVE | 0u) : 0x00u;
        memcpy(buf + 1u, in + 1u, 4u);
        buf[5] = 0x01u;
        memset(buf + 6u, 0, 4u);
        if (in[0] & 1u) add_second_finger(in, buf);
        else add_second_finger(NULL, NULL);
        return real_post(hid_device, buf, sizeof(buf));
    }
    return real_post(hid_device, report, report_len);
}

#if !ENABLE_STATE_TRACE && !defined(CURSOR_PINCH_TESTING)
HOOK_EXPORT int HIDDevicePostReport(void *hid_device, const void *report, size_t report_len) {
    static cursor_pinch_hid_post_fn real_post;
    if (!real_post) {
        real_post = (cursor_pinch_hid_post_fn)dlsym(RTLD_NEXT, "HIDDevicePostReport");
    }
    return cursor_pinch_intercept_post(hid_device, report, report_len, real_post);
}
#endif

static unsigned le16(const uint8_t *p) { return p[0] + ((unsigned)p[1] << 8); }

static void command(uint16_t type,uint8_t flags,const uint8_t *p,uint32_t len,void *ctx) {
    (void)type; (void)ctx;
    if (flags != BUS_FLAG_BINARY || len != 13 || !p || p[4] > 3 ||
            le16(p+5) >= 1024 || le16(p+7) >= 480 || le16(p+9) >= 1024 || le16(p+11) >= 480)
        return;
    uint32_t requested = ((uint32_t)p[0]<<24) | ((uint32_t)p[1]<<16) | ((uint32_t)p[2]<<8) | p[3];
    pthread_mutex_lock(&mutex);
    if (device && requested == token) {
        if (p[4] == 0) lift();
        else if (p[4] == 3) { if (held) last_sample = now_ms(); }
        else if (p[4] == 1 || held) {
            if (p[4] == 1) lift();
            unsigned x1 = le16(p+5), y1 = le16(p+7), x2 = le16(p+9), y2 = le16(p+11);
            last_report[0] = (uint8_t)(FINGER_FLAG_ACTIVE | 0u);
            put_le16(last_report+1, x1); put_le16(last_report+3, y1);
            last_report[5] = (uint8_t)(FINGER_FLAG_ACTIVE | 1u);
            put_le16(last_report+6, x2); put_le16(last_report+8, y2);
            held = true;
            pinch_frames++;
            int rc = api.post(device,last_report,sizeof(last_report));
            if (p[4] == 1)
                LOG_INFO(LOG_MODULE, "pinch press (%u,%u)-(%u,%u) rc=%d",
                         x1, y1, x2, y2, rc);
            if (rc != 0) {
                LOG_WARN(LOG_MODULE, "pinch HIDDevicePostReport failed rc=%d op=%u", rc, p[4]);
                lift();
            }
            last_sample = now_ms();
        }
    }
    pthread_mutex_unlock(&mutex);
}

void cursor_pinch_tick(void) {
    pthread_mutex_lock(&mutex);
    if (held && now_ms() - last_sample > 500) lift();
    pthread_mutex_unlock(&mutex);
}

static void setup(hook_setup_ctx_t *setup) {
    if (setup) cursor_pinch_prepare(setup->session);
}

static void teardown(void *session,void *request,int reason) {
    (void)reason;
    if (request) return;
    pthread_mutex_lock(&mutex);
    if (session == owner) {
        /* Release any in-flight 2-contact pinch, but keep device + g_upgraded_dev intact:
         * Eso_TouchScreen belongs to dio_manager and keeps its 129-byte multitouch
         * descriptor across sessions, so 5->10 byte promotion must stay active. */
        lift();
        owner = NULL;
    }
    pthread_mutex_unlock(&mutex);
}

static void init(void) {
    pthread_mutex_lock(&mutex);
    library = dlopen("/mnt/app/eso/lib/libairplay.so", RTLD_NOW | RTLD_LOCAL);
    if (!library) goto done;
#define RESOLVE(field,symbol) if (!(api.field = dlsym(library,symbol))) goto done
    RESOLVE(devices,"HIDCopyDevices"); RESOLVE(count,"CFArrayGetCount"); RESOLVE(at,"CFArrayGetValueAtIndex");
    RESOLVE(string,"CFStringCreateWithCString"); RESOLVE(data,"CFDataCreate"); RESOLVE(equal,"CFEqual");
    RESOLVE(retain,"CFRetain"); RESOLVE(release,"CFRelease");
    RESOLVE(copy,"HIDDeviceCopyProperty"); RESOLVE(set,"HIDDeviceSetProperty");
    api.post = dlsym(RTLD_NEXT, "HIDDevicePostReport");
    if (!api.post) api.post = dlsym(library, "HIDDevicePostReport");
    if (!api.post) goto done;
#undef RESOLVE
    api.data_len = dlsym(library, "CFDataGetLength");
    api.data_ptr = dlsym(library, "CFDataGetBytePtr");
    token = (uint32_t)now_ms() ^ ((uint32_t)getpid()<<16);
    ready = true;
done:
    if (!ready) LOG_WARN(LOG_MODULE, "MU1316 multitouch HID API unavailable");
    pthread_mutex_unlock(&mutex);
    bus_set_sticky(PINCH_READY,true);
    publish();
    bus_on(PINCH_INPUT,command,NULL);
}

static void shutdown_module(void) {
    bus_off(PINCH_INPUT);
    pthread_mutex_lock(&mutex);
    ready = false;
    lift();
    __atomic_store_n(&g_upgraded_dev, NULL, __ATOMIC_RELEASE);
    if (device) {
        api.release(device);
        device = NULL;
    }
    owner = NULL;
    publish();
    if (library) { dlclose(library); library = NULL; }
    pthread_mutex_unlock(&mutex);
}

const hook_module_def_t cursor_pinch_module = {
    .name="cursor-pinch", .priority=HOOK_PRIORITY_LOW,
    .on_init=init, .on_shutdown=shutdown_module, .airplay={.on_setup_request=setup, .on_teardown=teardown}
};
