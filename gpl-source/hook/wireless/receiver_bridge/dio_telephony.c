/* 0.7.15: the wireless iPhone's signal and calls into stock dio_manager,
 * the way wired CarPlay delivers them.
 *
 * Wired: dio reads the PPS telephony object, fills a CIAP2ClientEventProxy
 * payload and queues it to CDIOManager's client-event listener; the manager
 * forwards it to DSICarplay (updateTelephonyState / updateCallState), which
 * drives the status bar phone signal and the HMI's CarPlay call state.
 * Wireless: the iPhone sends the same data as iAP2 0x4158 / 0x4155, which
 * reached only tel_hook. Here the merged state is queued through the same
 * native proxy as Now Playing (now_playing_native_proxy), with the four
 * getter/queue functions found by dio_symbols.h (tel_*; 0 = off).
 *
 * Only wireless_iap2_receive calls dio_telephony_submit, so wired sessions
 * (which have the PPS path) are untouched. Nothing is sent before the CarPlay
 * screen stream; at session close each live call is sent once as ended.
 * Logs carry counts, enums and lengths only: never number, name or carrier. */
#include "dio_telephony.h"
#include "dio_symbols.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>

int now_playing_native_proxy(uint32_t proxy[12], int need_session);
extern void cp_np_log_line(const char *line) __attribute__((weak));

typedef void (*tel_set_fn)(void *, const char *, int, unsigned, int);

static pthread_mutex_t tel_lock = PTHREAD_MUTEX_INITIALIZER;
static struct tel_phone phone, phone_sent;
static int phone_sent_valid;
static struct tel_call calls[TEL_CALLS_MAX];
static unsigned call_count;
static unsigned phone_n, phone_ok, call_n, call_ok, off_logged;

static void tel_note(const char *line) {
    fprintf(stderr, "[dio-si] %s\n", line);
    if (cp_np_log_line) cp_np_log_line(line);
}

/* Once per reason: telephony stays off and nothing else changes. */
static int tel_off(unsigned bit, const char *reason) {
    if (!(off_logged & bit)) {
        char line[96];
        off_logged |= bit;
        snprintf(line, sizeof(line), "tel off reason=%s", reason);
        tel_note(line);
    }
    return 0;
}

static tel_set_fn tel_setter(void) {
    return (tel_set_fn)dlsym(RTLD_DEFAULT,
        "_ZN4util14UnicodeString89setStringEPKcNS_20UnicodeString_common8EncodingEjb");
}

static int tel_ready(const struct dio_symbols **out, tel_set_fn *set, uint32_t proxy[12], int need_session) {
    const struct dio_symbols *syms = dio_symbols();
    if (!syms || !syms->tel_phone_payload || !syms->tel_phone ||
        !syms->tel_call_payload || !syms->tel_call) return tel_off(1u, "symbols");
    *set = tel_setter();
    if (!*set) return tel_off(2u, "dlsym");
    if (!now_playing_native_proxy(proxy, need_session)) return 0;
    *out = syms;
    return 1;
}

/* Caller holds tel_lock. */
static int send_phone(const struct dio_symbols *syms, tel_set_fn set, uint32_t *proxy) {
    unsigned char *p = ((void *(*)(void *))(uintptr_t)syms->tel_phone_payload)(proxy);
    if (!p) return tel_off(4u, "phone-slot");
    uint32_t signal = phone.signal > 5 ? 5 : phone.signal;
    uint32_t registration = phone.registration > 6 ? 0 : phone.registration;
    memcpy(p + 0, &signal, 4);
    memcpy(p + 4, &registration, 4);
    p[8] = phone.airplane ? 1 : 0;
    if (phone.carrier[0]) set(p + 0x0c, phone.carrier, 3, 0, 0);
    ((void (*)(void *))(uintptr_t)syms->tel_phone)(proxy);
    phone_sent = phone;
    phone_sent_valid = 1;
    unsigned n = ++phone_ok;
    if (n <= 3 || n % 30 == 0) {
        char line[128];
        snprintf(line, sizeof(line), "tel phone sent n=%u signal=%u reg=%u airplane=%u carrier_len=%u",
                 n, (unsigned)signal, (unsigned)registration, phone.airplane ? 1u : 0u,
                 (unsigned)strlen(phone.carrier));
        tel_note(line);
    }
    return 1;
}

static int send_call(const struct dio_symbols *syms, tel_set_fn set, uint32_t *proxy,
                     const struct tel_call *c, uint32_t state) {
    unsigned char *p = ((void *(*)(void *))(uintptr_t)syms->tel_call_payload)(proxy);
    if (!p) return tel_off(8u, "call-slot");
    uint32_t direction = c->direction > 2 ? 0 : c->direction;
    if (state > 3) state = 0;
    if (c->number[0]) set(p + 0x00, c->number, 3, 0, 0);
    if (c->name[0]) set(p + 0x28, c->name, 3, 0, 0);
    memcpy(p + 0x50, &state, 4);
    memcpy(p + 0x54, &direction, 4);
    if (c->uuid[0]) set(p + 0x58, c->uuid, 3, 0, 0);
    ((void (*)(void *))(uintptr_t)syms->tel_call)(proxy);
    unsigned n = ++call_ok;
    if (n <= 10 || n % 30 == 0) {
        char line[160];
        snprintf(line, sizeof(line),
                 "tel call sent n=%u state=%u dir=%u id_len=%u num_len=%u name_len=%u live=%u",
                 n, (unsigned)state, (unsigned)direction, (unsigned)strlen(c->uuid),
                 (unsigned)strlen(c->number), (unsigned)strlen(c->name), call_count);
        tel_note(line);
    }
    return 1;
}

static int phone_known(void) { return phone.has_signal || phone.has_registration; }

/* From wireless_iap2_receive (CONTROL), for 0x4155 and 0x4158 only.
 * Returns 1 when sent, 0 when kept (or off), -1 on a bad frame. */
int dio_telephony_submit(const uint8_t *frame, size_t length) {
    const struct dio_symbols *syms = NULL;
    tel_set_fn set = NULL;
    uint32_t proxy[12] __attribute__((aligned(8)));
    int result = 0;
    if (length < 6) return -1;
    unsigned msgid = np_be16(frame + 4);
    pthread_mutex_lock(&tel_lock);
    if (msgid == 0x4158) {
        ++phone_n;
        int changed = tel_decode_phone(frame, length, &phone);
        if (changed < 0) { result = -1; tel_off(16u, "decode-phone"); }
        else if (phone_known() &&
                 (!phone_sent_valid || memcmp(&phone, &phone_sent, sizeof(phone))) &&
                 tel_ready(&syms, &set, proxy, 1))
            result = send_phone(syms, set, proxy);
    } else if (msgid == 0x4155) {
        struct tel_call u;
        ++call_n;
        if (tel_decode_call(frame, length, &u)) { result = -1; tel_off(32u, "decode-call"); }
        else {
            int i = tel_merge_call(calls, &call_count, &u);
            if (i < 0) {
                /* The first update after subscribing carries no UUID and no
                 * number: nothing to key it on. */
                if (call_n <= 3) {
                    char line[96];
                    snprintf(line, sizeof(line), "tel call kept n=%u (no id, mask=%x, live=%u)",
                             call_n, u.mask, call_count);
                    tel_note(line);
                }
            } else {
                struct tel_call c = calls[i];
                if (tel_ready(&syms, &set, proxy, 1)) result = send_call(syms, set, proxy, &c, c.state);
                if (c.state == 0) tel_drop_call(calls, &call_count, (unsigned)i);
            }
        }
    }
    pthread_mutex_unlock(&tel_lock);
    return result;
}

/* now_playing_session(): open=1 at the CarPlay screen stream SETUP (send the
 * phone state and live calls), open=0 at session teardown (each live call is
 * sent once as ended, so the HMI never keeps a stale CarPlay call). */
void dio_telephony_session(int open) {
    const struct dio_symbols *syms = NULL;
    tel_set_fn set = NULL;
    uint32_t proxy[12] __attribute__((aligned(8)));
    char line[96];
    unsigned sent = 0, live;
    pthread_mutex_lock(&tel_lock);
    live = call_count;
    if (open) {
        int phone_now = 0;
        if (tel_ready(&syms, &set, proxy, 1)) {
            if (phone_known()) phone_now = send_phone(syms, set, proxy);
            for (unsigned i = 0; i < call_count; ++i)
                if (tel_ready(&syms, &set, proxy, 1)) sent += (unsigned)send_call(syms, set, proxy, &calls[i], calls[i].state);
        }
        snprintf(line, sizeof(line), "tel session open sent phone=%d calls=%u live=%u", phone_now, sent, live);
    } else {
        for (unsigned i = 0; i < call_count; ++i)
            if (tel_ready(&syms, &set, proxy, 0)) sent += (unsigned)send_call(syms, set, proxy, &calls[i], 0);
        call_count = 0;
        phone_sent_valid = 0;
        snprintf(line, sizeof(line), "tel session close ended=%u live=%u", sent, live);
    }
    pthread_mutex_unlock(&tel_lock);
    if (open || live) tel_note(line);
}

/* A new iAP2 identification (new phone or new connection): forget the old
 * phone state. Live calls are kept; the session close already ended them. */
void dio_telephony_identify(void) {
    pthread_mutex_lock(&tel_lock);
    memset(&phone, 0, sizeof(phone));
    phone_sent_valid = 0;
    pthread_mutex_unlock(&tel_lock);
}
