/* Cluster map zoom policy (native/pcm4_zoom.h): record parsing, scale step to
 * changeMapZoomLevel mapping, bounds, pacing, reversal, expiry and clearing. */
#include "pcm4_zoom.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int parse(const char *text, struct pcm4_zoom_record *r)
{return pcm4_zoom_parse(text, strlen(text), r);}

static int drain(struct pcm4_zoom *z, uint64_t *now, int invert, int *dirs, int max)
{
    int n = 0, d;
    while (n < max) {
        if (pcm4_zoom_take(z, *now, invert, &d)) dirs[n++] = d;
        else if (!z->pending) break;
        *now += 10;
    }
    return n;
}

int main(void)
{
    struct pcm4_zoom z;
    struct pcm4_zoom_record r;
    uint64_t now = 1000;
    int dirs[32], n, d, i;

    /* Records: only one complete, well-formed record is accepted. */
    assert(!parse("PCM4ZOOM1\n17 3 -2 -1\nEND1\n", &r));
    assert(r.epoch == 17 && r.seq == 3 && r.total == -2 && r.step == -1);
    assert(parse("PCM4ZOOM1\n17 3 -2 -1\nEND1", &r));          /* partial */
    assert(parse("PCM4ZOOM1\n17 3 -2 -1\n", &r));
    assert(parse("PCM4ZOOM1\n17 0 -2 -1\nEND1\n", &r));        /* seq 0 */
    assert(parse("PCM4ZOOM1\n17 3 -2 0\nEND1\n", &r));         /* zero step */
    assert(parse("PCM4ZOOM1\n17 3 -2 9\nEND1\n", &r));         /* unclamped step */
    assert(parse("PCM4ZOOM1\n-17 3 -2 1\nEND1\n", &r));        /* signed epoch */
    assert(parse("PCM4ZOOM1\n17 3 x 1\nEND1\n", &r));
    assert(parse("PCM4ZOOM2\n17 3 -2 1\nEND1\n", &r));
    assert(parse("PCM4ZOOM1\n1234567890123456 3 -2 1\nEND1\n", &r));
    assert(pcm4_zoom_parse(NULL, 0, &r));
    puts("PASS: zoom record parser accepts one complete record only");

    /* Mapping: positive MapScale steps zoom out (1), negative zoom in (0);
     * invert flips it; one paced command per step. */
    pcm4_zoom_init(&z);
    assert(!pcm4_zoom_offer(&z, 3, now));
    n = drain(&z, &now, 0, dirs, 32);
    assert(n == 3 && dirs[0] == 1 && dirs[1] == 1 && dirs[2] == 1);
    now += 1000;
    assert(!pcm4_zoom_offer(&z, -2, now));
    n = drain(&z, &now, 0, dirs, 32);
    assert(n == 2 && dirs[0] == 0 && dirs[1] == 0);
    now += 1000;
    assert(!pcm4_zoom_offer(&z, 1, now) && pcm4_zoom_take(&z, now, 1, &d) && d == 0);
    now += 1000;
    assert(!pcm4_zoom_offer(&z, -1, now) && pcm4_zoom_take(&z, now, 1, &d) && d == 1);
    assert(pcm4_zoom_offer(&z, 0, now) == -1 && pcm4_zoom_offer(&z, 1, 0) == -1);
    puts("PASS: scale step sign maps to zoomDirection (out 1, in 0), invert knob flips it");

    /* Pacing: the second step waits PCM4_ZOOM_INTERVAL_MS. */
    now += 1000;
    assert(!pcm4_zoom_offer(&z, 2, now));
    assert(pcm4_zoom_take(&z, now, 0, &d));
    assert(!pcm4_zoom_take(&z, now + PCM4_ZOOM_INTERVAL_MS - 1, 0, &d));
    assert(pcm4_zoom_take(&z, now + PCM4_ZOOM_INTERVAL_MS, 0, &d) && !z.pending);
    puts("PASS: one step per interval");

    /* Bounds: per request and in total at most 8 pending steps. */
    now += 1000;
    assert(!pcm4_zoom_offer(&z, 100, now) && z.pending == PCM4_ZOOM_PENDING_MAX);
    assert(!pcm4_zoom_offer(&z, 5, now) && z.pending == PCM4_ZOOM_PENDING_MAX);
    n = drain(&z, &now, 0, dirs, 32);
    assert(n == PCM4_ZOOM_PENDING_MAX);
    now += 1000;
    assert(!pcm4_zoom_offer(&z, -100, now) && z.pending == -PCM4_ZOOM_PENDING_MAX);
    assert(pcm4_zoom_clear(&z) == PCM4_ZOOM_PENDING_MAX && !z.pending);
    puts("PASS: bounded queue of 8 steps");

    /* Reversal drops the unsent old direction and is due immediately. */
    now += 1000;
    assert(!pcm4_zoom_offer(&z, 4, now) && pcm4_zoom_take(&z, now, 0, &d) && d == 1);
    assert(!pcm4_zoom_offer(&z, -1, now + 1) && z.pending == -1);
    assert(pcm4_zoom_take(&z, now + 1, 0, &d) && d == 0 && !z.pending);
    puts("PASS: reversal clears the old direction");

    /* Expiry: steps not sent within the tail after the last input are dropped. */
    now += 1000;
    assert(!pcm4_zoom_offer(&z, 3, now));
    assert(!pcm4_zoom_take(&z, now + PCM4_ZOOM_TAIL_MS + 1, 0, &d) && !z.pending && z.expired);
    puts("PASS: stale steps expire");

    /* Observation: the first record after a clear is only a baseline; the
     * cumulative total survives a missed record; an HMI restart (new epoch)
     * takes only its own step; deltas are clamped. */
    pcm4_zoom_init(&z);
    assert(!parse("PCM4ZOOM1\n5 10 7 1\nEND1\n", &r) && pcm4_zoom_observe(&z, &r) == 0);
    assert(pcm4_zoom_observe(&z, &r) == 0);
    assert(!parse("PCM4ZOOM1\n5 12 9 1\nEND1\n", &r) && pcm4_zoom_observe(&z, &r) == 2);
    assert(!parse("PCM4ZOOM1\n6 1 -1 -1\nEND1\n", &r) && pcm4_zoom_observe(&z, &r) == -1);
    assert(!parse("PCM4ZOOM1\n6 9 39 8\nEND1\n", &r) && pcm4_zoom_observe(&z, &r) == PCM4_ZOOM_PENDING_MAX);
    assert(z.dropped == 1);
    /* A clear (teardown, hide, gate closed) forgets the baseline. */
    pcm4_zoom_clear(&z);
    assert(!parse("PCM4ZOOM1\n6 10 40 1\nEND1\n", &r) && pcm4_zoom_observe(&z, &r) == 0);
    /* No record before the gate opened: an empty baseline takes the first step. */
    pcm4_zoom_clear(&z);
    memset(&z.base, 0, sizeof(z.base)); z.based = 1;
    assert(!parse("PCM4ZOOM1\n6 11 41 1\nEND1\n", &r) && pcm4_zoom_observe(&z, &r) == 1);
    puts("PASS: baseline, cumulative total, HMI restart and clearing");

    /* Teardown clearing returns the dropped count and leaves nothing to send. */
    pcm4_zoom_init(&z); now += 1000;
    for (i = 0; i < 3; i++) assert(!pcm4_zoom_offer(&z, 1, now));
    assert(pcm4_zoom_clear(&z) == 3 && !pcm4_zoom_take(&z, now, 0, &d) && z.cleared == 1);
    puts("PASS: teardown clears pending steps");
    return 0;
}
