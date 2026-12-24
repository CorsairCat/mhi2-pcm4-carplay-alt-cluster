/* 0.6.12: now_playing.c delivery on the PCM4 path with stand-in native calls:
 * early frames replay after capture, the first delivery is full, later
 * deliveries send only what changed, shuffle/repeat come from ids 5/6. */
#define _GNU_SOURCE
#include "now_playing.c"
#include <assert.h>
static unsigned char manager[64], track_slot[256], playback_slot[64];
static unsigned tracks, playbacks, elapsed_calls, last_elapsed;
static char title[64], artist[64];
static void *resolve(uint32_t a, uint32_t b) { (void)a; (void)b; return manager + 8; }
static void *track_payload(void *p) { (void)p; memset(track_slot, 0, sizeof track_slot); return track_slot; }
static void *playback_payload(void *p) { (void)p; memset(playback_slot, 0, sizeof playback_slot); return playback_slot; }
static void track(void *p) { (void)p; ++tracks; memcpy(title, track_slot, sizeof title - 1); memcpy(artist, track_slot + 84, sizeof artist - 1); }
static void playback(void *p) { (void)p; ++playbacks; }
static void elapsed(void *p, unsigned ms) { (void)p; ++elapsed_calls; last_elapsed = ms; }
void set_string(void *slot, const char *text, int enc, unsigned n, int b)
    __asm__("_ZN4util14UnicodeString89setStringEPKcNS_20UnicodeString_common8EncodingEjb");
void set_string(void *slot, const char *text, int enc, unsigned n, int b) {
    (void)enc; (void)n; (void)b; strncpy(slot, text, 39);
}
static struct dio_symbols syms;
const struct dio_symbols *dio_symbols(void) { return &syms; }
static size_t frame(uint8_t *out, const char *song, int status, int elapsed_ms, int shuffle) {
    size_t n = 6, g;
    out[0] = out[1] = 0x40; out[4] = 0x50; out[5] = 1;
    if (song) {
        size_t len = strlen(song) + 1;
        g = n; n += 4; out[g + 2] = 0; out[g + 3] = 0;
        out[n] = 0; out[n + 1] = (uint8_t)(4 + len); out[n + 2] = 0; out[n + 3] = 1;
        memcpy(out + n + 4, song, len); n += 4 + len;
        out[g] = (uint8_t)((n - g) >> 8); out[g + 1] = (uint8_t)(n - g);
    }
    g = n; n += 4; out[g + 2] = 0; out[g + 3] = 1;
    if (status >= 0) { uint8_t t[] = {0, 5, 0, 0, (uint8_t)status}; memcpy(out + n, t, 5); n += 5; }
    if (elapsed_ms >= 0) { uint8_t t[] = {0, 8, 0, 1, 0, 0, (uint8_t)(elapsed_ms >> 8), (uint8_t)elapsed_ms}; memcpy(out + n, t, 8); n += 8; }
    if (shuffle >= 0) { uint8_t t[] = {0, 5, 0, 5, (uint8_t)shuffle}; memcpy(out + n, t, 5); n += 5; }
    out[g] = (uint8_t)((n - g) >> 8); out[g + 1] = (uint8_t)(n - g);
    out[2] = (uint8_t)(n >> 8); out[3] = (uint8_t)n;
    return n;
}
/* 0.7.13: a track group only, with optional persistent ID, title and artist. */
static size_t track_frame(uint8_t *out, int pid, const char *song, const char *who) {
    size_t n = 10;
    memset(out, 0, 10); out[0] = out[1] = 0x40; out[4] = 0x50; out[5] = 1;
    if (pid >= 0) {
        uint8_t t[12] = {0, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, (uint8_t)pid};
        memcpy(out + n, t, 12); n += 12;
    }
    const char *txt[2] = {song, who}; const uint8_t ids[2] = {1, 12};
    for (int i = 0; i < 2; ++i) if (txt[i]) {
        size_t len = strlen(txt[i]) + 1;
        out[n] = 0; out[n + 1] = (uint8_t)(4 + len); out[n + 2] = 0; out[n + 3] = ids[i];
        memcpy(out + n + 4, txt[i], len); n += 4 + len;
    }
    out[6] = (uint8_t)((n - 6) >> 8); out[7] = (uint8_t)(n - 6);
    out[2] = (uint8_t)(n >> 8); out[3] = (uint8_t)n;
    return n;
}
int main(void) {
    uint8_t f[512];
    syms.np_resolve_listener = (uintptr_t)resolve;
    syms.np_track_payload = (uintptr_t)track_payload; syms.np_track = (uintptr_t)track;
    syms.np_playback_payload = (uintptr_t)playback_payload; syms.np_playback = (uintptr_t)playback;
    syms.np_elapsed = (uintptr_t)elapsed;
    manager[16] = 7;  /* listener token */
    /* 1. Track and status before capture: not delivered, kept. */
    assert(now_playing_submit(f, frame(f, "First Song", 1, -1, -1)) == 0);
    assert(tracks == 0 && playbacks == 0);
    assert(now_playing_capture(manager) == 1);
    /* 2. First frame after capture is elapsed-only: the kept track and
     *    status go out with it (a full delivery). */
    assert(now_playing_submit(f, frame(f, NULL, -1, 4000, -1)) == 1);
    assert(tracks == 1 && playbacks == 1 && elapsed_calls == 1 && last_elapsed == 4000);
    assert(!strcmp(title, "First Song"));
    /* 3. Later elapsed-only frames send only elapsed. */
    assert(now_playing_submit(f, frame(f, NULL, -1, 5000, -1)) == 1);
    assert(tracks == 1 && playbacks == 1 && elapsed_calls == 2);
    /* 4. Shuffle (id 5) goes out with playback; the slot holds status then shuffle. */
    assert(now_playing_submit(f, frame(f, NULL, 1, -1, 2)) == 1);
    assert(playbacks == 2 && playback_slot[0] == 1 && playback_slot[4] == 2);
    /* 5. New song: track re-sent once. */
    assert(now_playing_submit(f, frame(f, "Second Song", -1, -1, -1)) == 1);
    assert(tracks == 2 && !strcmp(title, "Second Song"));
    /* 6. A new capture (new session) clears state and the next frame is full again. */
    manager[16] = 8;
    assert(now_playing_capture(manager) == 1);
    assert(now_playing_submit(f, frame(f, "Third Song", 0, -1, -1)) == 1);
    assert(tracks == 3 && playbacks == 3);
    assert(now_playing_submit(f, frame(f, NULL, -1, 100, -1)) == 1);
    assert(tracks == 3 && playbacks == 3 && elapsed_calls == 3);
    /* 7. 0.7.13: artist first, then the title of the same track (same ID):
     *    the artist is kept and goes out with the title. */
    assert(now_playing_submit(f, track_frame(f, 21, NULL, "Artist A")) == 1);
    assert(now_playing_submit(f, track_frame(f, 21, "Song A", NULL)) == 1);
    assert(!strcmp(title, "Song A") && !strcmp(artist, "Artist A"));
    /* 8. A title frame without an ID does not wipe an ID'd track's artist. */
    assert(now_playing_submit(f, track_frame(f, -1, "Song A (Live)", NULL)) == 1);
    assert(!strcmp(title, "Song A (Live)") && !strcmp(artist, "Artist A"));
    /* 9. Same title, new ID (a different recording): old artist is dropped. */
    unsigned before = tracks;
    assert(now_playing_submit(f, track_frame(f, 22, "Song A (Live)", NULL)) == 1);
    assert(tracks == before + 1 && !strcmp(title, "Song A (Live)") && artist[0] == 0);
    /* 10. A new ID alone re-sends the track, cleared, so stale text leaves. */
    assert(now_playing_submit(f, track_frame(f, 23, NULL, NULL)) == 1);
    assert(tracks == before + 2 && title[0] == 0 && artist[0] == 0);
    /* 11. New ID with title and artist in one frame: both kept. */
    assert(now_playing_submit(f, track_frame(f, 24, "Song B", "Artist B")) == 1);
    assert(!strcmp(title, "Song B") && !strcmp(artist, "Artist B"));
    /* 12. ID frames before capture: kept, replayed whole after capture. */
    pthread_mutex_lock(&lock); ready = 0; memset(&early, 0, sizeof early); pthread_mutex_unlock(&lock);
    assert(now_playing_submit(f, track_frame(f, 30, NULL, "Artist C")) == 0);
    assert(now_playing_submit(f, track_frame(f, 30, "Song C", NULL)) == 0);
    manager[16] = 10;
    assert(now_playing_capture(manager) == 1);
    assert(now_playing_submit(f, frame(f, NULL, -1, 200, -1)) == 1);
    assert(!strcmp(title, "Song C") && !strcmp(artist, "Artist C"));
    puts("Now Playing ID merge: artist before title kept, ID-less title keeps artist, same title new ID clears, ID-only clears, pre-capture ID replay PASS");
    puts("Now Playing replay: early frames kept, first delivery full, deltas after, shuffle id 5, new capture resets PASS");
    return 0;
}
