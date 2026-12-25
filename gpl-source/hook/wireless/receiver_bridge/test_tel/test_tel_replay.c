/* 0.7.15: dio_telephony.c with stand-in native getters/queues: merge of
 * partial 0x4158 updates, nothing before the session, session open/close,
 * call life, keyless updates, clamping, byte offsets, no text in logs. */
#define _GNU_SOURCE
#include "now_playing.c"
#include "dio_telephony.c"
#include <assert.h>
#include <unistd.h>
#include <fcntl.h>

static unsigned char manager[64], track_slot[256], playback_slot[64];
static unsigned char phone_slot[0x34], call_slot[0x80];
static unsigned phones, calls_sent;
static unsigned char last_phone[0x34], last_call[0x80];
static int route_ok = 1;
static void *resolve(uint32_t a, uint32_t b) { (void)a; (void)b; return route_ok ? manager + 8 : NULL; }
static void *track_payload(void *p) { (void)p; memset(track_slot, 0, sizeof track_slot); return track_slot; }
static void *playback_payload(void *p) { (void)p; memset(playback_slot, 0, sizeof playback_slot); return playback_slot; }
static void track(void *p) { (void)p; }
static void playback(void *p) { (void)p; }
static void elapsed(void *p, unsigned ms) { (void)p; (void)ms; }
static void *phone_payload(void *p) { (void)p; memset(phone_slot, 0, sizeof phone_slot); return phone_slot; }
static void *call_payload(void *p) { (void)p; memset(call_slot, 0, sizeof call_slot); return call_slot; }
static void phone_queue(void *p) { (void)p; ++phones; memcpy(last_phone, phone_slot, sizeof last_phone); }
static void call_queue(void *p) { (void)p; ++calls_sent; memcpy(last_call, call_slot, sizeof last_call); }
void set_string(void *slot, const char *text, int enc, unsigned n, int b)
    __asm__("_ZN4util14UnicodeString89setStringEPKcNS_20UnicodeString_common8EncodingEjb");
void set_string(void *slot, const char *text, int enc, unsigned n, int b) {
    (void)enc; (void)n; (void)b; strncpy(slot, text, 39);
}
static struct dio_symbols syms;
const struct dio_symbols *dio_symbols(void) { return &syms; }

static size_t param(uint8_t *f, size_t n, unsigned id, const void *v, size_t len) {
    f[n] = (uint8_t)((len + 4) >> 8); f[n + 1] = (uint8_t)(len + 4); f[n + 2] = 0; f[n + 3] = (uint8_t)id;
    memcpy(f + n + 4, v, len);
    return n + 4 + len;
}
static size_t finish(uint8_t *f, size_t n, unsigned msgid) {
    f[0] = f[1] = 0x40; f[2] = (uint8_t)(n >> 8); f[3] = (uint8_t)n; f[4] = (uint8_t)(msgid >> 8); f[5] = (uint8_t)msgid;
    return n;
}
static size_t comm(uint8_t *f, int signal, int reg, int airplane, const char *carrier) {
    size_t n = 6; uint8_t b;
    if (signal >= 0) { b = (uint8_t)signal; n = param(f, n, 0, &b, 1); }
    if (reg >= 0) { b = (uint8_t)reg; n = param(f, n, 1, &b, 1); }
    if (airplane >= 0) { b = (uint8_t)airplane; n = param(f, n, 2, &b, 1); }
    if (carrier) n = param(f, n, 4, carrier, strlen(carrier) + 1);
    b = 1; n = param(f, n, 5, &b, 1);
    return finish(f, n, 0x4158);
}
static size_t callu(uint8_t *f, const char *number, const char *name, int status, int dir, const char *uuid) {
    size_t n = 6; uint8_t b;
    if (number) n = param(f, n, 0, number, strlen(number) + 1);
    if (name) n = param(f, n, 1, name, strlen(name) + 1);
    if (status >= 0) { b = (uint8_t)status; n = param(f, n, 2, &b, 1); }
    if (dir >= 0) { b = (uint8_t)dir; n = param(f, n, 3, &b, 1); }
    if (uuid) n = param(f, n, 4, uuid, strlen(uuid) + 1);
    return finish(f, n, 0x4155);
}
static uint32_t u32(const unsigned char *p) { uint32_t v; memcpy(&v, p, 4); return v; }

int main(void) {
    uint8_t f[512];
    char logbuf[16384];
    int pipefd[2], saved;
    syms.np_resolve_listener = (uintptr_t)resolve;
    syms.np_track_payload = (uintptr_t)track_payload; syms.np_track = (uintptr_t)track;
    syms.np_playback_payload = (uintptr_t)playback_payload; syms.np_playback = (uintptr_t)playback;
    syms.np_elapsed = (uintptr_t)elapsed;
    syms.tel_phone_payload = (uintptr_t)phone_payload; syms.tel_phone = (uintptr_t)phone_queue;
    syms.tel_call_payload = (uintptr_t)call_payload; syms.tel_call = (uintptr_t)call_queue;
    memset(manager + 16, 0x11, 8);
    assert(pipe(pipefd) == 0);
    fcntl(pipefd[0], F_SETFL, O_NONBLOCK);
    saved = dup(2); dup2(pipefd[1], 2);

    /* 2. Before capture and session: nothing is sent. */
    assert(dio_telephony_submit(f, comm(f, 3, 2, 0, "CarrierX")) == 0);
    assert(dio_telephony_submit(f, callu(f, "5550100", "Alice Test", 4, 2, "UUID-1")) == 0);
    assert(phones == 0 && calls_sent == 0);
    assert(now_playing_capture(manager));
    assert(dio_telephony_submit(f, comm(f, 3, -1, -1, NULL)) == 0);   /* no session yet */
    assert(phones == 0);
    /* Session open sends the phone state and the live call. */
    now_playing_session(1);
    assert(phones == 1 && calls_sent == 1);
    /* 8. Offsets. */
    assert(u32(last_phone + 0) == 3 && u32(last_phone + 4) == 2 && last_phone[8] == 0);
    assert(strcmp((char *)last_phone + 0x0c, "CarrierX") == 0);
    assert(strcmp((char *)last_call + 0x00, "5550100") == 0 && strcmp((char *)last_call + 0x28, "Alice Test") == 0);
    assert(u32(last_call + 0x50) == 1 && u32(last_call + 0x54) == 2);
    assert(strcmp((char *)last_call + 0x58, "UUID-1") == 0);

    /* 1. Signal-only update still carries registration, airplane, carrier. */
    assert(dio_telephony_submit(f, comm(f, 1, -1, -1, NULL)) == 1);
    assert(phones == 2 && u32(last_phone) == 1 && u32(last_phone + 4) == 2);
    assert(strcmp((char *)last_phone + 0x0c, "CarrierX") == 0);
    /* Unchanged update: not sent again. */
    assert(dio_telephony_submit(f, comm(f, 1, -1, -1, NULL)) == 0 && phones == 2);
    /* 6. Clamping. */
    assert(dio_telephony_submit(f, comm(f, 9, 9, 1, NULL)) == 1);
    assert(u32(last_phone) == 5 && u32(last_phone + 4) == 0 && last_phone[8] == 1);

    /* 3. Call life: ringing incoming -> 3/1, active -> 1, held -> 2, ended -> 0 and removed. */
    assert(dio_telephony_submit(f, callu(f, "5550199", "Bob Test", 2, 1, "UUID-2")) == 1);
    assert(u32(last_call + 0x50) == 3 && u32(last_call + 0x54) == 1 && call_count == 2);
    assert(dio_telephony_submit(f, callu(f, NULL, NULL, 4, -1, "UUID-2")) == 1);
    assert(u32(last_call + 0x50) == 1 && strcmp((char *)last_call, "5550199") == 0);  /* merged */
    assert(dio_telephony_submit(f, callu(f, NULL, NULL, 5, -1, "UUID-2")) == 1);
    assert(u32(last_call + 0x50) == 2);
    assert(dio_telephony_submit(f, callu(f, NULL, NULL, 0, -1, "UUID-2")) == 1);
    assert(u32(last_call + 0x50) == 0 && call_count == 1);
    /* 5. Status-only update without UUID and number: nothing sent. */
    unsigned before = calls_sent;
    assert(dio_telephony_submit(f, callu(f, NULL, NULL, 4, -1, NULL)) == 0 && calls_sent == before);
    /* Malformed TLV chain rejected, state unchanged. */
    size_t bad = comm(f, 2, -1, -1, NULL); f[7] = 0xff;
    assert(dio_telephony_submit(f, bad) == -1 && u32(last_phone) == 5);

    /* 4. Session close ends the live call once and empties the table. */
    before = calls_sent;
    now_playing_session(0);
    assert(calls_sent == before + 1 && u32(last_call + 0x50) == 0 && call_count == 0);
    assert(strcmp((char *)last_call + 0x58, "UUID-1") == 0);
    /* After close nothing is sent; a new identify forgets the phone. */
    assert(dio_telephony_submit(f, comm(f, 4, -1, -1, NULL)) == 0);
    dio_telephony_identify();
    assert(!phone_known());

    /* 7. Route no longer resolves: nothing is sent. */
    now_playing_session(1);
    route_ok = 0;
    before = phones;
    assert(dio_telephony_submit(f, comm(f, 2, 1, 0, NULL)) == 0 && phones == before);
    route_ok = 1;

    /* Symbols off: nothing is sent, Now Playing path untouched. */
    syms.tel_call = 0;
    assert(dio_telephony_submit(f, comm(f, 1, 1, 0, NULL)) == 0);
    syms.tel_call = (uintptr_t)call_queue;

    /* Long carrier is cut, not refused. */
    char longname[300]; memset(longname, 'a', sizeof longname - 1); longname[299] = 0;
    assert(dio_telephony_submit(f, comm(f, 2, 1, 0, longname)) == 1);

    /* 10. Logs: none of the number, name, carrier or UUID text. */
    fflush(stderr); dup2(saved, 2);
    ssize_t got = read(pipefd[0], logbuf, sizeof logbuf - 1);
    logbuf[got > 0 ? got : 0] = 0;
    assert(strstr(logbuf, "tel session open"));
    assert(!strstr(logbuf, "5550100") && !strstr(logbuf, "5550199") && !strstr(logbuf, "Alice") &&
           !strstr(logbuf, "Bob") && !strstr(logbuf, "CarrierX") && !strstr(logbuf, "UUID-"));
    puts("PASS");
    return 0;
}
