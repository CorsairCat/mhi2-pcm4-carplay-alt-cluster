/* Host test of hook/wireless/spatial103.c against test doubles (stubs.c):
 *   off          settings switch off: nothing is added or answered
 *   profile-off  switch on, firmware profile not enabled: same as off
 *   stereo       switch on, decoder library missing: AAC-LC stereo offer only
 *   full         APAC 5.1.2 session end to end: offer, SETUP, encrypted TCP
 *                packets, 6-channel output, call priority, pause, flush,
 *                stereo AAC inside the same stream, teardown
 *   sixrefused   the device refuses six channels: stereo fold-down
 * Each mode is its own process: the profile decision is made once. */
#include "stubs.h"
#include "wireless/spatial103.h"
#include "wireless/spatial103_core.h"
#include "wireless/stock210_abi.h"
#include "audio/apap_crypto.h"
#include "audio/buffered_wireless.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static const uint8_t key[32] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
                                 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32 };
static uint8_t session[4096 + 8192], http[512], stream[256];

static void *S(const char *s) { return CFStringCreateWithCString(NULL, s, 0); }
static void *dict(void) { return CFDictionaryCreateMutable(NULL, 0, NULL, NULL); }
static void *array(void) { return CFArrayCreateMutable(NULL, 0, NULL); }
static void seti(void *d, const char *k, int64_t v) { CFDictionarySetInt64(d, S(k), v); }
static void setv(void *d, const char *k, void *v) { CFDictionarySetValue(d, S(k), v); }
static void *getv(void *d, const char *k) { return CFDictionaryGetValue(d, S(k)); }
static int64_t geti(void *d, const char *k) { int err = 0; int64_t v = CFDictionaryGetInt64(d, S(k), &err); CHECK(!err); return v; }
static int has_string(void *a, const char *s)
{
    long i; char text[64]; extern int CFStringGetCString(const void *, char *, long, unsigned);
    for (i = 0; a && i < CFArrayGetCount(a); ++i)
        if (CFStringGetCString(CFArrayGetValueAtIndex(a, i), text, sizeof(text), 0) && !strcmp(text, s)) return 1;
    return 0;
}
static void wait_for(int *value, int at_least, int ms)
{ while (*value < at_least && ms-- > 0) usleep(1000); }

static void *fresh_info(void)
{
    void *info = dict(), *formats = array(), *main_entry = dict();
    seti(main_entry, "type", 100);
    CFArrayAppendValue(formats, main_entry);
    setv(info, "audioFormats", formats);
    return info;
}

static void *descriptor(int64_t index)
{
    void *d = dict();
    seti(d, "type", 103); seti(d, "audioFormatIndex", index);
    setv(d, "shk", stub_data(key, sizeof(key)));
    seti(d, "packetFormatAPAP", 1); seti(d, "spf", 1024);
    setv(d, "audioType", S("media"));
    seti(d, "audioFormat", index == 23 ? 0x800000 : 0);
    seti(d, "supportsDynamicStreamID", 1);
    return d;
}

/* One control request as the 210 HTTP layer hands it over. */
static int request(const char *method, const char *path, void *body, int *handled)
{
    static uint8_t message[8400];
    static void *cell;
    int result = -1;
    memset(message, 0, sizeof(message));
    cp210_set(message, CP210_MSG_METHOD_PTR, (uint32_t)(uintptr_t)method);
    cp210_set(message, CP210_MSG_METHOD_LENGTH, (uint32_t)strlen(method));
    cp210_set(message, CP210_MSG_PATH_PTR, (uint32_t)(uintptr_t)path);
    cp210_set(message, CP210_MSG_PATH_LENGTH, (uint32_t)strlen(path));
    cell = body;
    if (body) {
        cp210_set(message, CP210_MSG_BODY_PTR, (uint32_t)(uintptr_t)&cell);
        cp210_set(message, CP210_MSG_BODY_OFFSET, sizeof(cell));
    }
    stub.reply_status = 0; stub.reply_dict = NULL;
    *handled = cp_spatial103_request(http, message, session, &result);
    return result;
}

/* Sender side of spa_apap_open (extension variant), as upstream's test. */
static size_t uleb(uint8_t *p, uint64_t v) { size_t n = 0; do { p[n] = (uint8_t)((v & 0x7f) | (v > 0x7f ? 0x80 : 0)); v >>= 7; n++; } while (v); return n; }
static size_t seal(uint8_t *out, uint32_t sequence, int index, const uint8_t *cookie, size_t cookie_len)
{
    uint8_t plain[128], header[15], nonce[8], poly_key[64], zeros[64], mac[512], *body = out + 4 + 15;
    size_t n = 0, at = 0, pad, total, i;
    uint64_t media = (uint64_t)sequence * 1024u;
    n += uleb(plain + n, SPA_APAP_TLV_FORMAT_INDEX); n += uleb(plain + n, 1); plain[n++] = (uint8_t)index;
    if (cookie_len) { n += uleb(plain + n, SPA_APAP_TLV_MAGIC_COOKIE); n += uleb(plain + n, cookie_len); memcpy(plain + n, cookie, cookie_len); n += cookie_len; }
    plain[n++] = SPA_APAP_TLV_END;
    memset(plain + n, 0x5a, 16); n += 16;                       /* the access unit */
    for (i = 0; i < 8; ++i) header[i] = (uint8_t)(media >> (56 - 8 * i));
    header[8] = 0; header[9] = 0; header[10] = 0xbb; header[11] = 0x80;
    header[12] = (uint8_t)(sequence >> 16); header[13] = (uint8_t)(sequence >> 8); header[14] = (uint8_t)sequence;
    for (i = 0; i < 8; ++i) nonce[i] = (uint8_t)(0xa0 + i + sequence);
    memset(zeros, 0, sizeof(zeros));
    spa_chacha20_xor(key, nonce, 0, zeros, sizeof(zeros), poly_key);
    spa_chacha20_xor(key, nonce, 1, plain, n, body);
    memcpy(mac, header, 12); at = 12; memset(mac + at, 0, 4); at += 4;
    memcpy(mac + at, body, n); at += n;
    pad = n & 15u; if (pad) { memset(mac + at, 0, 16 - pad); at += 16 - pad; }
    memset(mac + at, 0, 16); mac[at] = 12; mac[at + 8] = (uint8_t)n; at += 16;
    spa_poly1305_mac(poly_key, mac, at, body + n);
    memcpy(body + n + 16, nonce, 8);
    memcpy(out + 4, header, 15);
    total = 4 + 15 + n + 24;
    out[0] = 0; out[1] = 0; out[2] = (uint8_t)(total >> 8); out[3] = (uint8_t)total;
    return total;
}
static void send_packets(int fd, uint32_t first, unsigned count, int index, uint8_t channels)
{
    uint8_t frame[512];
    unsigned i;
    for (i = 0; i < count; ++i) {
        size_t n = seal(frame, first + i, index, &channels, index == 23 ? 0 : 1);
        CHECK(send(fd, frame, n, 0) == (ssize_t)n);
    }
}
static int connect_data(void)
{
    struct sockaddr_in a;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons((uint16_t)stub.real_port);
    return connect(fd, (struct sockaddr *)&a, sizeof(a)) ? (close(fd), -1) : fd;
}

/* Everything a phone can try while the feature is off. */
static void nothing_happens(void)
{
    void *info = fresh_info(), *req = dict(), *resp = dict(), *features = array(), *params = dict();
    hook_setup_ctx_t setup;
    unsigned before;
    int handled = 1;
    CFArrayAppendValue(features, S("mainBuffered"));
    setv(req, "features", features);
    seti(params, "rate", 1);
    before = stub.mutations;
    CHECK(cp_spatial103_info(session, info) == 0);
    CHECK(CFArrayGetCount(getv(info, "audioFormats")) == 1 && !getv(info, "mainBufferedInfo"));
    memset(&setup, 0, sizeof(setup));
    setup.session = session; setup.request = req; setup.response = resp;
    cp_spatial103_setup_response(&setup);
    CHECK(setup.result == 0 && !getv(resp, "enabledFeatures"));
    CHECK(stub.mutations == before);                      /* /info and the SETUP answer are untouched */
    CHECK(spa_buffered_wireless_validate(session, descriptor(66)) != 0);   /* a 103 SETUP is refused as before */
    CHECK(spa_buffered_wireless_validate(session, descriptor(23)) != 0);
    request("SETRATEANCHORTIME", "rtsp://x", params, &handled); CHECK(!handled);
    request("FLUSHBUFFERED", "rtsp://x", params, &handled); CHECK(!handled);
    request("SETMAGICCOOKIE", "rtsp://x", NULL, &handled); CHECK(!handled);
    CHECK(stub.replies == 0);
    /* Stock streams pass straight through. */
    CHECK(AudioStreamPrepare(stream) == 0 && stub.prepare_calls == 1);
    AudioStreamStop(stream, 0); CHECK(stub.stop_calls == 1);
    cp_spatial103_teardown(session, NULL);
    CHECK(stub.nv_opens == 0 && stub.type_calls == 0 && stub.down_calls == 0);
}

static void stereo_only(void)
{
    void *info = fresh_info(), *entry, *ext;
    CHECK(cp_spatial103_info(session, info) == 1);
    CHECK(CFArrayGetCount(getv(info, "audioFormats")) == 2);
    entry = CFArrayGetValueAtIndex(getv(info, "audioFormats"), 1);
    ext = getv(entry, "audioOutputFormatsExtended");
    CHECK(geti(entry, "type") == 103 && CFArrayGetCount(ext) == 1 && stub_number(CFArrayGetValueAtIndex(ext, 0)) == 23);
    CHECK(spa_buffered_wireless_validate(session, descriptor(66)) != 0);
    CHECK(spa_buffered_wireless_validate(session, descriptor(65)) != 0);
    CHECK(spa_buffered_wireless_validate(session, descriptor(23)) == 0);
    {   /* 0.8.6: stereo only (no APAC) -> mainBufferedInfo without the Dolby label flag. */
        hook_setup_ctx_t setup;
        void *req = dict(), *resp = dict(), *features = array();
        CFArrayAppendValue(features, S("mainBuffered")); setv(req, "features", features);
        memset(&setup, 0, sizeof(setup)); setup.session = session; setup.request = req; setup.response = resp;
        cp_spatial103_setup_response(&setup);
        info = fresh_info();
        CHECK(cp_spatial103_info(session, info) == 1 && getv(info, "mainBufferedInfo"));
        CHECK(!getv(getv(info, "mainBufferedInfo"), "DCXEnabled"));
    }
    cp_spatial103_teardown(session, NULL);
}

static void full(int six_refused)
{
    void *info = fresh_info(), *entry, *ext, *req, *resp, *features, *streams, *answer, *params, *bad;
    hook_setup_ctx_t setup;
    unsigned before;
    int handled = 0, fd, writes, opens, i;
    if (six_refused) stub.nv_max_channels = 2;
    /* Offer. */
    CHECK(cp_spatial103_info(session, info) == 1);
    entry = CFArrayGetValueAtIndex(getv(info, "audioFormats"), 1);
    ext = getv(entry, "audioOutputFormatsExtended");
    CHECK(geti(entry, "type") == 103 && geti(entry, "audioOutputFormats") == 0x400000 && CFArrayGetCount(ext) == 3);
    CHECK(stub_number(CFArrayGetValueAtIndex(ext, 0)) == 66 && stub_number(CFArrayGetValueAtIndex(ext, 1)) == 65 &&
          stub_number(CFArrayGetValueAtIndex(ext, 2)) == 23);
    CHECK(!getv(info, "mainBufferedInfo"));                /* not before the feature is negotiated */
    /* Control SETUP: only when the phone proposed the feature. */
    req = dict(); resp = dict(); features = array();
    CFArrayAppendValue(features, S("screen")); setv(req, "features", features);
    memset(&setup, 0, sizeof(setup)); setup.session = session; setup.request = req; setup.response = resp;
    before = stub.mutations;
    cp_spatial103_setup_response(&setup);
    CHECK(stub.mutations == before && !getv(resp, "enabledFeatures"));
    CFArrayAppendValue(features, S("mainBuffered"));
    streams = array(); CFArrayAppendValue(streams, S("screen")); setv(resp, "enabledFeatures", streams);
    cp_spatial103_setup_response(&setup);
    CHECK(has_string(getv(resp, "enabledFeatures"), "mainBuffered") && has_string(getv(resp, "enabledFeatures"), "screen"));
    info = fresh_info();
    CHECK(cp_spatial103_info(session, info) == 1 && getv(info, "mainBufferedInfo"));
    /* 0.8.6: APAC offered -> Dolby label flag set to the CF true singleton. */
    CHECK(getv(getv(info, "mainBufferedInfo"), "DCXEnabled") == kCFLBooleanTrue);
    /* A request before any stream exists is answered, never an error. */
    params = dict(); seti(params, "rate", 1);
    request("GETANCHOR", "rtsp://x", params, &handled); CHECK(handled && stub.reply_status == 200);
    /* Media SETUP. */
    bad = descriptor(66); seti(bad, "spf", 480);
    CHECK(spa_buffered_wireless_validate(session, bad) != 0);
    CHECK(spa_buffered_wireless_validate(session, descriptor(66)) == 0);
    req = dict(); resp = dict(); streams = array();
    CFArrayAppendValue(streams, descriptor(66)); setv(req, "streams", streams);
    memset(&setup, 0, sizeof(setup)); setup.session = session; setup.request = req; setup.response = resp;
    cp_spatial103_setup_response(&setup);
    CHECK(setup.result == 0);
    answer = CFArrayGetValueAtIndex(getv(resp, "streams"), 0);
    CHECK(geti(answer, "type") == 103 && geti(answer, "dataPort") == 6032 && geti(answer, "audioBufferSize") == 21168000);
    CHECK(geti(answer, "streamID") != 0 && geti(answer, "arrivalToRenderLatencyMs") == 180);
    /* Audio arrives, but nothing plays before the phone says so. */
    fd = connect_data(); CHECK(fd >= 0);
    send_packets(fd, 0, 30, 66, 8);
    usleep(200000);
    CHECK(stub.nv_opens == 0 && stub.type_calls == 0);
    params = dict(); seti(params, "rate", 1); seti(params, "rtpTime", 0); seti(params, "mediaTimeValue", 0); seti(params, "mediaTimeScale", 48000);
    seti(params, "networkTimeSecs", 5); seti(params, "networkTimeFrac", 0);
    request("SETRATEANCHORTIME", "rtsp://x", params, &handled);
    CHECK(handled && stub.reply_status == 200 && !stub.reply_dict);
    wait_for((int *)&stub.nv_writes, 3, 3000);
    CHECK(stub.nv_writes >= 3 && !strcmp(stub.nv_name, "MPL5") && stub.nv_rate == 48000 && stub.nv_bytes == 2);
    CHECK(stub.type_calls == 1 && stub.type_last == 1);   /* media route claimed once */
    if (!six_refused) {
        /* 5.1.2 folded to 5.1: L+Ltm/2 R+Rtm/2 C LFE Ls+Ltm/2 Rs+Rtm/2, mask 0xFC. */
        static const float want[6] = { 0.20f, 0.40f, 0.30f, 0.40f, 0.60f, 0.80f };
        CHECK(stub.nv_channels == 6 && stub.nv_mask == 0xFC && stub.nv_meta_rate == 48000);
        for (i = 0; i < 12; ++i) CHECK(stub.nv_first[i] == cp103_s16(want[i % 6]));
    } else {
        CHECK(stub.nv_channels == 2 && stub.nv_mask == 0xC0);
        CHECK(stub.nv_first[0] == cp103_s16(0.7071f * (0.20f + 0.7071f * 0.30f + 0.7071f * 0.60f)));
        CHECK(stub.nv_first[1] == cp103_s16(0.7071f * (0.40f + 0.7071f * 0.30f + 0.7071f * 0.80f)));
        close(fd);
        cp_spatial103_teardown(session, NULL);
        CHECK(stub.nv_open == 0);
        return;
    }
    /* Position report while playing: from the session clock, status 0. */
    params = dict(); seti(params, "rate", 1);
    request("GETANCHOR", "rtsp://x", params, &handled);
    CHECK(handled && stub.reply_status == 200 && stub.reply_dict && geti(stub.reply_dict, "networkTimeSecs") == 1000);
    CHECK(geti(stub.reply_dict, "status") == 0 && geti(stub.reply_dict, "mediaTimeScale") == 48000);
    /* A call: our device handle is closed before stock prepares its stream,
     * and we do not tear the route down under the call. */
    memset(stream, 0, sizeof(stream));
    { int32_t v = 100; memcpy(stream + 108, &v, 4); v = 3; memcpy(stream + 112, &v, 4); }
    CHECK(AudioStreamPrepare(stream) == 0 && stub.prepare_calls == 1);
    CHECK(stub.device_open_at_prepare == 0 && stub.nv_open == 0 && stub.down_calls == 0);
    { int32_t v = 100; memcpy(stream + 108, &v, 4); }
    send_packets(fd, 30, 20, 66, 8);
    usleep(150000);
    writes = (int)stub.nv_writes; opens = stub.nv_opens;
    usleep(250000);
    CHECK((int)stub.nv_writes == writes && stub.nv_opens == opens);   /* silent while the call owns the route */
    /* Call over: buffered media comes back by itself. */
    AudioStreamStop(stream, 0);
    wait_for((int *)&stub.nv_writes, writes + 2, 3000);
    CHECK((int)stub.nv_writes >= writes + 2 && stub.type_calls == 2 && stub.nv_channels == 6);
    /* A realtime media stream (type 102) takes the device the same way; the
     * alternate stream (101, prompts) is none of our business. */
    { int32_t v = 101; memcpy(stream + 108, &v, 4); }
    CHECK(AudioStreamPrepare(stream) == 0 && stub.device_open_at_prepare == 1);
    AudioStreamStop(stream, 0);
    { int32_t v = 102; memcpy(stream + 108, &v, 4); v = 1; memcpy(stream + 112, &v, 4); }
    CHECK(AudioStreamPrepare(stream) == 0 && stub.device_open_at_prepare == 0 && stub.nv_open == 0);
    AudioStreamStop(stream, 0);
    send_packets(fd, 50, 10, 66, 8);
    writes = (int)stub.nv_writes;
    wait_for((int *)&stub.nv_writes, writes + 1, 3000);
    CHECK(stub.nv_open == 1 && stub.nv_channels == 6);
    /* A stereo AAC item inside the same stream: stereo out, no upmix. */
    send_packets(fd, 60, 30, 23, 0);
    for (i = 0; i < 4000 && !(stub.nv_channels == 2 && stub.nv_writes && stub.nv_first[0] == 1000); ++i) usleep(1000);
    CHECK(stub.nv_channels == 2 && stub.nv_mask == 0xC0 && stub.nv_first[0] == 1000 && stub.nv_first[1] == -1000);
    /* Pause: answered with a position, device released, route given back. */
    params = dict(); seti(params, "rate", 0);
    request("SETRATEANCHORTIME", "rtsp://x", params, &handled);
    CHECK(handled && stub.reply_status == 200 && stub.reply_dict && geti(stub.reply_dict, "mediaTimeScale") == 48000);
    for (i = 0; i < 2000 && stub.nv_open; ++i) usleep(1000);
    CHECK(stub.nv_open == 0 && stub.down_calls == 1);
    /* Flush everything queued, then resume with new audio. */
    params = dict(); seti(params, "flushUntilSeq", 100); seti(params, "flushUntilMediaTimeValue", 100 * 1024); seti(params, "flushUntilMediaTimeScale", 48000);
    request("FLUSHBUFFERED", "rtsp://x", params, &handled);
    CHECK(handled && stub.reply_status == 200 && stub.reply_dict);
    params = dict();
    request("FLUSHBUFFERED", "rtsp://x", params, &handled); CHECK(handled && stub.reply_status == 400);
    request("SETMAGICCOOKIE", "rtsp://x", NULL, &handled); CHECK(handled && stub.reply_status == 200);
    request("SETRATE", "rtsp://x", NULL, &handled); CHECK(handled && stub.reply_status == 400);
    request("OPTIONS", "*", NULL, &handled); CHECK(!handled);
    request("POST", "/feedback", NULL, &handled); CHECK(!handled);
    params = dict(); seti(params, "rate", 1); seti(params, "mediaTimeValue", 101 * 1024); seti(params, "mediaTimeScale", 48000);
    request("SETRATE", "rtsp://x", params, &handled);
    CHECK(handled && stub.reply_status == 200 && stub.reply_dict && geti(stub.reply_dict, "rtpTime") == 101 * 1024);
    writes = (int)stub.nv_writes;
    send_packets(fd, 90, 5, 66, 6);                      /* late packets from before the flush: dropped */
    send_packets(fd, 101, 30, 66, 6);                    /* APAC 5.1 */
    wait_for((int *)&stub.nv_writes, writes + 3, 4000);
    CHECK((int)stub.nv_writes >= writes + 3 && stub.nv_channels == 6 && stub.nv_mask == 0xFC);
    { static const float want[6] = { 0.10f, 0.20f, 0.30f, 0.40f, 0.50f, 0.60f };   /* L R C LFE Ls Rs */
      for (i = 0; i < 12; ++i) CHECK(stub.nv_first[i] == cp103_s16(want[i % 6])); }
    /* Session ends (also the Wi-Fi drop path: stock tears the session down). */
    cp_spatial103_teardown(session, NULL);
    CHECK(stub.nv_open == 0 && stub.down_calls == 2);
    close(fd);
    CHECK(connect_data() < 0);                            /* data port closed */
    request("SETRATE", "rtsp://x", params, &handled); CHECK(!handled);
    /* A new session starts clean. */
    CHECK(cp_spatial103_info(session + 4096, fresh_info()) == 1);
    CHECK(spa_buffered_wireless_validate(session + 4096, descriptor(65)) == 0);
    cp_spatial103_teardown(session + 4096, NULL);
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "";
    session[85] = 2; session[4096 + 85] = 2;
    { void *clock = session; memcpy(session + 5072, &clock, sizeof(clock)); }   /* the session clock slot */
    if (!strcmp(mode, "off") || !strcmp(mode, "profile-off")) nothing_happens();
    else if (!strcmp(mode, "stereo")) stereo_only();
    else if (!strcmp(mode, "full")) full(0);
    else if (!strcmp(mode, "sixrefused")) full(1);
    else { fprintf(stderr, "mode?\n"); return 2; }
    printf("%s ", mode);
    return 0;
}
