/*
 * Host tests for wired route guidance (r5).
 *
 *   core:        test_pcm4_iap2_rgd [RE_DIR]
 *                RE_DIR holds cn/ and us/ with ipod-drvr-iap2.so and mm-ipod:
 *                the plan and patch run against each real image mapped at a
 *                fake base with its relocations applied.
 *   integration: built with -DRGD_INTEGRATION, pcm4_iap2_rgd.c
 *                (-DRGD_HOST_TEST) and the shared hook sources (rgd_hook.c,
 *                rgd_tlv.c, iap2_protocol.c): identification append, the
 *                [ident] lists, 0x5200, decoding to bus frames on a local
 *                19810 listener, rejection fallback.
 */
#include "pcm4_iap2_rgd_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ------------------------------------------------------------------------ */

/* ------------------------------------------------------------------------ */
/* A driver image mapped at a fake base. */

typedef struct {
    uint32_t base, size;
    uint8_t *mem;
    int fail_writes_at;            /* nth write fails (readback differs); 0 = never */
    int writes;
} image_t;

static uint32_t rd(void *u, uint32_t a)
{
    image_t *im = (image_t *)u;
    uint32_t v;
    if (a < im->base || a + 4 > im->base + im->size) return 0xdeadbeefu;
    memcpy(&v, im->mem + (a - im->base), 4);
    return v;
}

static void wr(void *u, uint32_t a, uint32_t v)
{
    image_t *im = (image_t *)u;
    im->writes++;
    if (im->fail_writes_at && im->writes == im->fail_writes_at) return;
    if (a < im->base || a + 4 > im->base + im->size) return;
    memcpy(im->mem + (a - im->base), &v, 4);
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static uint8_t *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b;
    long len;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = (uint8_t *)malloc((size_t)len);
    if (b && fread(b, 1, (size_t)len, f) != (size_t)len) { free(b); b = NULL; }
    fclose(f);
    if (b) *n = (size_t)len;
    return b;
}

/* PT_LOAD segments, then R_ARM_RELATIVE and R_ARM_JUMP_SLOT (lazy: PLT0+base). */
/* SCRATCH bytes past the image stand in for the add-on's own writable data. */
#define SCRATCH 0x1000u
static int map_image(const char *path, uint32_t base, image_t *im, uint32_t *file_size)
{
    size_t n = 0, i;
    uint8_t *f = slurp(path, &n);
    uint32_t phoff, top = 0, dyn = 0, dynsz = 0, rel = 0, relsz = 0, jmprel = 0, pltrelsz = 0;
    uint16_t phnum;
    if (!f) return -1;
    *file_size = (uint32_t)n;
    phoff = le32(f + 28);
    phnum = le16(f + 44);
    for (i = 0; i < phnum; i++) {
        const uint8_t *p = f + phoff + 32 * i;
        if (le32(p) == 1 && le32(p + 8) + le32(p + 20) > top) top = le32(p + 8) + le32(p + 20);
        if (le32(p) == 2) { dyn = le32(p + 8); dynsz = le32(p + 16); }
    }
    top = (top + 3u) & ~3u;
    im->base = base;
    im->size = top + SCRATCH;
    im->mem = (uint8_t *)calloc(1, top + SCRATCH);
    memset(im->mem + top, 0xa5, SCRATCH);          /* a failed write never reads back as written */
    for (i = 0; i < phnum; i++) {
        const uint8_t *p = f + phoff + 32 * i;
        if (le32(p) == 1) memcpy(im->mem + le32(p + 8), f + le32(p + 4), le32(p + 16));
    }
    for (i = 0; i + 8 <= dynsz; i += 8) {
        uint32_t tag = le32(im->mem + dyn + i), val = le32(im->mem + dyn + i + 4);
        if (tag == 17) rel = val;
        if (tag == 18) relsz = val;
        if (tag == 23) jmprel = val;
        if (tag == 2) pltrelsz = val;
    }
    for (i = 0; i < relsz + pltrelsz; i += 8) {
        uint32_t at = i < relsz ? rel + i : jmprel + (i - relsz);
        uint32_t off = le32(im->mem + at), info = le32(im->mem + at + 4);
        uint32_t v;
        if ((info & 0xff) == 23 || (info & 0xff) == 22) {
            memcpy(&v, im->mem + off, 4);
            v += base;
            memcpy(im->mem + off, &v, 4);
        }
    }
    free(f);
    return 0;
}

static void test_image(const char *dir, const char *region)
{
    char path[512], why[96];
    image_t im;
    const rgd_profile_t *p;
    rgd_plan_t pl;
    rgd_mem_t m;
    rgd_hooks_t h = { 0x70001000u, 0x70002000u, 0x70003000u, 0x70004000u, 0x70005000u, 0, 0 };
    uint32_t base = 0x78100000u, fsize = 0, scratch, i;

    memset(&im, 0, sizeof(im));
    snprintf(path, sizeof(path), "%s/%s/ipod-drvr-iap2.so", dir, region);
    if (map_image(path, base, &im, &fsize) != 0) { fprintf(stderr, "skip %s (no image)\n", path); return; }
    p = rgd_profile_by_size(fsize);
    CHECK(p != NULL);
    if (!p) return;
    CHECK(strcmp(p->name, strcmp(region, "cn") == 0 ? "mu0815" : "mu1476") == 0);
    {
        size_t n = 0;
        uint8_t *e;
        snprintf(path, sizeof(path), "%s/%s/mm-ipod", dir, region);
        e = slurp(path, &n);
        if (e) {
            CHECK(n == RGD_EXE_SIZE);
            free(e);
        }
        snprintf(path, sizeof(path), "%s/%s/ipod-drvr-iap2.so", dir, region);
    }
    scratch = base + im.size - SCRATCH;
    h.devn_msgs = scratch;
    h.transport_name = scratch + 0x800u;
    m.rd = rd; m.wr = wr; m.u = &im;

    CHECK(rgd_plan(&m, base, p, &pl, why, sizeof(why)) == 0);
    if (why[0]) fprintf(stderr, "%s: %s\n", region, why);
    CHECK(pl.orig_builder == base + RGD_DRV_BUILDER_LAST);
    CHECK(pl.recv_ret == base + 0x125e8u);
    CHECK(pl.orig_cfg >= base + RGD_DRV_PLT_START && pl.orig_cfg < base + RGD_DRV_PLT_END);
    CHECK(pl.devn == base + p->ctrl_table + 12u * 0x4eu && pl.devn_msgs == base + p->g4e_msgs);

    /* A profile for the other build must not pass on this image. */
    {
        size_t k;
        for (k = 0; k < rgd_profile_count(); k++) {
            const rgd_profile_t *o = rgd_profile_at(k);
            if (o != p) CHECK(rgd_plan(&m, base, o, &pl, why, sizeof(why)) != 0);
        }
        CHECK(rgd_plan(&m, base, p, &pl, why, sizeof(why)) == 0);
    }
    /* Bound GOT values are accepted too. */
    wr(&im, base + p->got_cfg_find, RGD_EXE_CFG_FIND);
    wr(&im, base + p->got_memcpy, 0x101c78u);
    CHECK(rgd_plan(&m, base, p, &pl, why, sizeof(why)) == 0);

    /* Failed writes: everything changed is restored. Writes: group 0x52 (3),
     * the 0x4E copy (45), its pointer (49), its count (50), identification
     * (51), ipod_cfg_find (52), memcpy (53). */
    {
        static const int at[] = { 2, 30, 49, 50, 52, 53 };
        size_t k;
        for (k = 0; k < sizeof(at) / sizeof(at[0]); k++) {
            im.writes = 0;
            im.fail_writes_at = at[k];
            CHECK(rgd_apply(&m, &pl, &h) == -1);
            im.fail_writes_at = 0;
            CHECK(rd(&im, pl.group) == 0 && rd(&im, pl.group + 4) == 0 && rd(&im, pl.group + 8) == 0);
            CHECK(rd(&im, pl.devn + 4) == pl.devn_msgs && rd(&im, pl.devn + 8) == RGD_DEVN_STOCK_COUNT);
            CHECK(rd(&im, pl.ident_slot) == pl.orig_builder);
            CHECK(rd(&im, pl.got_cfg) == pl.orig_cfg);
        }
    }

    CHECK(rgd_apply(&m, &pl, &h) == 5);
    CHECK(rd(&im, pl.group) == h.group_name && rd(&im, pl.group + 4) == h.group_msgs &&
          rd(&im, pl.group + 8) == RGD_GROUP_COUNT);
    CHECK(rd(&im, pl.ident_slot) == h.ident_builder);
    CHECK(rd(&im, pl.got_cfg) == h.cfg_find);
    CHECK(rd(&im, pl.got_memcpy) == h.memcpy_tap);
    /* Group 0x4E: stock records unchanged at their index, 0x4E0E at 14. */
    CHECK(rd(&im, pl.devn + 4) == h.devn_msgs && rd(&im, pl.devn + 8) == RGD_DEVN_COUNT);
    for (i = 0; i < 3u * RGD_DEVN_STOCK_COUNT; i++) CHECK(rd(&im, h.devn_msgs + 4u * i) == rd(&im, pl.devn_msgs + 4u * i));
    for (; i < 3u * 14u; i++) CHECK(rd(&im, h.devn_msgs + 4u * i) == 0u);
    CHECK(rd(&im, h.devn_msgs + 12u * 14u) == h.transport_name && rd(&im, h.devn_msgs + 12u * 14u + 4u) == 2u &&
          rd(&im, h.devn_msgs + 12u * 14u + 8u) == 0u);
    CHECK(rd(&im, h.devn_msgs + 12u * 1u + 4u) == 17u && rd(&im, h.devn_msgs + 12u * 10u + 4u) == 10u);
    /* Patched once: a second plan refuses (group 0x52 is taken). */
    CHECK(rgd_plan(&m, base, p, &pl, why, sizeof(why)) != 0);
    /* One stock word off: refused (group 0x50 count; group 0x4E count). */
    free(im.mem);
    map_image(path, base, &im, &fsize);
    wr(&im, base + p->ctrl_table + 12u * 0x50u + 8, 5);
    CHECK(rgd_plan(&m, base, p, &pl, why, sizeof(why)) != 0);
    free(im.mem);
    map_image(path, base, &im, &fsize);
    wr(&im, base + p->ctrl_table + 12u * 0x4eu + 8, 12);
    CHECK(rgd_plan(&m, base, p, &pl, why, sizeof(why)) != 0);
    CHECK(strstr(why, "0x4e") != NULL);
    free(im.mem);
    /* Unknown size: no profile. */
    CHECK(rgd_profile_by_size(fsize + 1) == NULL);
    printf("image %s: ok (%s)\n", region, p->name);
}

/* ------------------------------------------------------------------------ */
/* Link layer */

struct seen { int n; uint16_t ids[16]; size_t lens[16]; uint8_t bytes[16][64]; };

static void cb(void *u, uint16_t id, const uint8_t *msg, size_t len)
{
    struct seen *s = (struct seen *)u;
    if (s->n < 16) {
        s->ids[s->n] = id;
        s->lens[s->n] = len;
        memcpy(s->bytes[s->n], msg, len < 64 ? len : 64);
    }
    s->n++;
}

static size_t packet(uint8_t *out, uint8_t ctl, uint8_t seq, uint8_t session, const uint8_t *pl, size_t n)
{
    size_t len = 9 + (n ? n + 1 : 0);
    out[0] = 0xff; out[1] = 0x5a; out[2] = (uint8_t)(len >> 8); out[3] = (uint8_t)len;
    out[4] = ctl; out[5] = seq; out[6] = 0; out[7] = session; out[8] = 0;
    if (n) { memcpy(out + 9, pl, n); out[9 + n] = 0; }
    return len;
}

static size_t msg(uint8_t *out, uint16_t id, size_t body)
{
    size_t len = 6 + body, i;
    out[0] = 0x40; out[1] = 0x40; out[2] = (uint8_t)(len >> 8); out[3] = (uint8_t)len;
    out[4] = (uint8_t)(id >> 8); out[5] = (uint8_t)id;
    for (i = 0; i < body; i++) out[6 + i] = (uint8_t)i;
    return len;
}

static void feed_payload(rgd_link_t *l, struct seen *s, uint8_t seq, uint8_t session,
                         const uint8_t *data, size_t len)
{
    static uint8_t p[RGD_ASM_MAX + 128];
    if (len > sizeof(p) - 10) { CHECK(0); return; }
    size_t n = packet(p, 0x40, seq, session, data, len);
    rgd_link_feed(l, p, n, cb, s);
}

static void start_link(rgd_link_t *l, struct seen *s)
{
    uint8_t ident[6];
    rgd_link_init(l);
    memset(s, 0, sizeof(*s));
    feed_payload(l, s, 1, 10, ident, msg(ident, RGD_MSG_IDENT_START, 0));
    CHECK(s->n == 1 && s->ids[0] == RGD_MSG_IDENT_START);
    s->n = 0;
}

static void test_link_splits(void)
{
    static rgd_link_t l;
    struct seen s;
    uint8_t m[80];
    size_t a = msg(m, 0x5201, 44), b = msg(m + a, 0x5202, 24);
    size_t cut, passed = 0;

    /* Every split of two messages, including both six-byte headers. At
     * cut 32 the second packet completes 0x5201 and contains all of 0x5202. */
    for (cut = 1; cut < a + b; cut++) {
        start_link(&l, &s);
        feed_payload(&l, &s, 2, 10, m, cut);
        feed_payload(&l, &s, 3, 10, m + cut, a + b - cut);
        if (s.n == 2 && s.ids[0] == 0x5201 && s.ids[1] == 0x5202 &&
            s.lens[0] == a && s.lens[1] == b && !l.dropped &&
            !memcmp(s.bytes[0], m, a) && !memcmp(s.bytes[1], m + a, b)) {
            passed++;
        } else {
            fprintf(stderr, "split %zu: %d callbacks, dropped=%lu\n", cut, s.n, l.dropped);
        }
    }
    printf("link splits: %zu/%zu\n", passed, a + b - 1);
    CHECK(passed == a + b - 1);

    /* A fragment tail immediately followed by another partial header. */
    start_link(&l, &s);
    feed_payload(&l, &s, 2, 10, m, 32);
    feed_payload(&l, &s, 3, 10, m + 32, a - 32 + 2);
    CHECK(s.n == 1 && s.ids[0] == 0x5201);
    feed_payload(&l, &s, 4, 10, m + a + 2, b - 2);
    CHECK(s.n == 2 && !memcmp(s.bytes[1], m + a, b));

    /* Duplicate fragment and unrelated session in the middle of a header. */
    start_link(&l, &s);
    feed_payload(&l, &s, 2, 10, m, 3);
    feed_payload(&l, &s, 2, 10, m, 3);
    feed_payload(&l, &s, 3, 11, m + a, b);
    for (cut = 3; cut < a + b; cut++)
        feed_payload(&l, &s, (uint8_t)(cut + 1), 10, m + cut, 1);
    CHECK(s.n == 2 && !memcmp(s.bytes[0], m, a) && !memcmp(s.bytes[1], m + a, b));
}

static void test_link_boundaries(void)
{
    static rgd_link_t l;
    static uint8_t m[RGD_ASM_MAX + 64];
    struct seen s;
    size_t a, b;
    uint8_t rst[9];

    /* Ignore the entire unwanted body, even if it looks like a message. */
    start_link(&l, &s);
    a = msg(m, 0x5001, 12);
    msg(m + 6, 0x5201, 6);
    b = msg(m + a, 0x5202, 0);
    feed_payload(&l, &s, 2, 10, m, 6);
    feed_payload(&l, &s, 3, 10, m + 6, a + b - 6);
    CHECK(s.n == 1 && s.ids[0] == 0x5202 && !l.dropped);

    /* Exactly full, then one byte over the reassembly limit. */
    for (a = RGD_ASM_MAX; a <= RGD_ASM_MAX + 1; a++) {
        start_link(&l, &s);
        msg(m, 0x5201, a - 6);
        b = msg(m + a, 0x5204, 0);
        feed_payload(&l, &s, 2, 10, m, 12);
        feed_payload(&l, &s, 3, 10, m + 12, a + b - 12);
        if (a == RGD_ASM_MAX) {
            CHECK(s.n == 2 && s.lens[0] == a && s.ids[1] == 0x5204 && !l.dropped);
        } else {
            CHECK(s.n == 1 && s.ids[0] == 0x5204 && l.dropped == 1);
        }
    }

    /* A malformed split header must not poison the next packet. */
    start_link(&l, &s);
    msg(m, 0x5201, 0);
    m[3] = 5;
    feed_payload(&l, &s, 2, 10, m, 3);
    feed_payload(&l, &s, 3, 10, m + 3, 3);
    feed_payload(&l, &s, 4, 10, m, msg(m, 0x5202, 0));
    CHECK(s.n == 1 && s.ids[0] == 0x5202);

    /* A new control session cannot inherit the old fragment. */
    start_link(&l, &s);
    msg(m, 0x5201, 8);
    feed_payload(&l, &s, 2, 10, m, 8);
    feed_payload(&l, &s, 3, 11, m, msg(m, RGD_MSG_IDENT_START, 0));
    feed_payload(&l, &s, 4, 11, m, msg(m, 0x5202, 0));
    CHECK(s.n == 2 && s.ids[0] == RGD_MSG_IDENT_START && s.ids[1] == 0x5202);

    /* A reset discards the partial message and requires fresh identification. */
    start_link(&l, &s);
    a = msg(m, 0x5201, 8);
    feed_payload(&l, &s, 2, 10, m, 8);
    rgd_link_feed(&l, rst, packet(rst, 0x10, 3, 0, NULL, 0), cb, &s);
    feed_payload(&l, &s, 4, 10, m, a);
    CHECK(s.n == 0);
    feed_payload(&l, &s, 5, 10, m, msg(m, RGD_MSG_IDENT_START, 0));
    CHECK(s.n == 1 && s.ids[0] == RGD_MSG_IDENT_START);
}

static void test_link(void)
{
    static rgd_link_t l;
    struct seen s;
    uint8_t m[400], p[512], two[1024];
    size_t n, k;
    memset(&s, 0, sizeof(s));
    rgd_link_init(&l);

    /* Before StartIdentification nothing is trusted. */
    n = packet(p, 0x40, 1, 10, m, msg(m, 0x5201, 4));
    rgd_link_feed(&l, p, n, cb, &s);
    CHECK(s.n == 0);
    n = packet(p, 0x40, 2, 10, m, msg(m, 0x1d00, 0));
    rgd_link_feed(&l, p, n, cb, &s);
    CHECK(s.n == 1 && s.ids[0] == 0x1d00 && l.ctrl_session == 10);
    /* A retransmission (same seq/session/length) is skipped. */
    rgd_link_feed(&l, p, n, cb, &s);
    CHECK(s.n == 1);
    /* Another session and unwanted IDs are ignored. */
    n = packet(p, 0x40, 3, 11, m, msg(m, 0x5201, 4));
    rgd_link_feed(&l, p, n, cb, &s);
    n = packet(p, 0x40, 4, 10, m, msg(m, 0x5001, 4));
    rgd_link_feed(&l, p, n, cb, &s);
    CHECK(s.n == 1);
    /* SYN and ACK-only packets. */
    n = packet(p, 0x80, 5, 10, m, msg(m, 0x5201, 4));
    rgd_link_feed(&l, p, n, cb, &s);
    n = packet(p, 0x40, 6, 0, NULL, 0);
    rgd_link_feed(&l, p, n, cb, &s);
    CHECK(s.n == 1);
    /* Two packets in one copy. */
    n = packet(two, 0x40, 7, 10, m, msg(m, 0x5201, 10));
    n += packet(two + n, 0x40, 8, 10, m, msg(m, 0x5202, 20));
    rgd_link_feed(&l, two, n, cb, &s);
    CHECK(s.n == 3 && s.ids[1] == 0x5201 && s.lens[1] == 16 && s.ids[2] == 0x5202 && s.lens[2] == 26);
    /* A message split over three packets. */
    k = msg(m, 0x5204, 300);
    n = packet(p, 0x40, 9, 10, m, 100);
    rgd_link_feed(&l, p, n, cb, &s);
    n = packet(p, 0x40, 10, 10, m + 100, 100);
    rgd_link_feed(&l, p, n, cb, &s);
    CHECK(s.n == 3);
    n = packet(p, 0x40, 11, 10, m + 200, k - 200);
    rgd_link_feed(&l, p, n, cb, &s);
    CHECK(s.n == 4 && s.ids[3] == 0x5204 && s.lens[3] == k);
    /* Truncated copy: nothing read past n. */
    n = packet(p, 0x40, 12, 10, m, msg(m, 0x5201, 10));
    rgd_link_feed(&l, p, n - 3, cb, &s);
    CHECK(s.n == 4);
    /* 0x1D02 / 0x1D03 are wanted. */
    CHECK(rgd_wanted(0x1d02) && rgd_wanted(0x1d03) && !rgd_wanted(0x1d01) && !rgd_wanted(0x5300));
    CHECK(rgd_wanted(0x4e0e) && !rgd_wanted(0x4e0a) && !rgd_wanted(0x4e0d));
    printf("link: ok\n");
}

static void test_misc(void)
{
    char out[64];
    uint8_t params[64];
    size_t n = 0;
    const uint8_t *v;
    size_t vl;
    uint8_t id[] = { 0x40,0x40,0x00,0x14,0x1d,0x01, 0x00,0x06,0x00,0x02,0xab,0xcd, 0x00,0x08,0x00,0x1e,1,2,3,4 };

    CHECK(strcmp(rgd_cfg_merge(NULL, RGD_RECV_MSGS, out, sizeof(out)), RGD_RECV_MSGS) == 0);
    CHECK(strcmp(rgd_cfg_merge("", RGD_SEND_MSGS, out, sizeof(out)), RGD_SEND_MSGS) == 0);
    CHECK(strcmp(rgd_cfg_merge("0x4e0a", RGD_SEND_MSGS, out, sizeof(out)), "0x4e0a,0x5200,0x5203") == 0);
    CHECK(strcmp(rgd_cfg_merge("0x4e0a", RGD_SEND_MSGS, out, 10), "0x4e0a") == 0);

    v = rgd_ident_param(id, sizeof(id), 0x1e, &vl);
    CHECK(v && vl == 4 && v[0] == 1 && v[3] == 4);
    CHECK(rgd_ident_param(id, sizeof(id), 0x1f, &vl) == NULL);

    /* Component 0x16 with ID 0x0010, a string param, and component 0x12 with 0x0011. */
    {
        const uint8_t a[] = { 0x00,0x0a,0x00,0x16, 0x00,0x06,0x00,0x00,0x00,0x10 };
        const uint8_t b[] = { 0x00,0x06,0x00,0x0c, 'e','n' };
        const uint8_t c[] = { 0x00,0x0a,0x00,0x12, 0x00,0x06,0x00,0x00,0x00,0x11 };
        memcpy(params + n, a, sizeof(a)); n += sizeof(a);
        memcpy(params + n, b, sizeof(b)); n += sizeof(b);
        CHECK(rgd_free_component_id(params, n, 0x10) == 0x11);
        memcpy(params + n, c, sizeof(c)); n += sizeof(c);
        CHECK(rgd_free_component_id(params, n, 0x10) == 0x12);
        CHECK(rgd_free_component_id(params, n, 0x20) == 0x20);
        CHECK(rgd_free_component_id(NULL, 0, 0x10) == 0x10);
    }
    {
        uint8_t h[16];
        rgd_bus_header(h, 7, 0x0020, 1, 300);
        CHECK(memcmp(h, "CPHB", 4) == 0 && h[7] == 7 && h[8] == 0 && h[9] == 0x20 && h[10] == 1 &&
              h[11] == 0 && h[14] == 1 && h[15] == 44);
    }
    /* 0x4E0E: parameter 0 is the Bluetooth address text. */
    {
        static const struct { const char *s; size_t n; int r; } cases[] = {
            { "AA:BB:CC:DD:EE:0F", 17, 0 }, { "aa:bb:cc:dd:ee:0f", 18, 0 },   /* with its NUL */
            { "AABBCCDDEE0F", 12, 0 }, { "aa-bb-cc-dd-ee-0f", 17, 0 },
            { "AA:BB:CC:DD:EE", 14, 1 }, { "AA:BB:CC:DD:EE:0F:11", 20, 1 }, { "AA::BB:CC:DD:EE:0F", 18, 1 },
            { "A:ABB:CC:DD:EE:0F", 17, 1 }, { "AA:BB:CC:DD:EE:0G", 17, 1 }, { "00:00:00:00:00:00", 17, 1 },
            { "AA:BB:CC:DD:EE:0F:", 18, 1 }, { "", 0, 1 }, { "AA:BB:CC:DD:EE:0F\0x", 19, 1 },
        };
        size_t k;
        for (k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
            uint8_t mm[64], a[6] = { 0 };
            size_t pl = 4 + cases[k].n, total = 6 + pl;
            mm[0] = 0x40; mm[1] = 0x40; mm[2] = (uint8_t)(total >> 8); mm[3] = (uint8_t)total; mm[4] = 0x4e; mm[5] = 0x0e;
            mm[6] = (uint8_t)(pl >> 8); mm[7] = (uint8_t)pl; mm[8] = 0; mm[9] = 0;
            memcpy(mm + 10, cases[k].s, cases[k].n);
            CHECK(rgd_transport_bt(mm, total, a) == cases[k].r);
            if (cases[k].r == 0) CHECK(a[0] == 0xaa && a[1] == 0xbb && a[4] == 0xee && a[5] == 0x0f);
        }
        {
            /* Only the USB identifier (parameter 1): no address. */
            uint8_t mm[] = { 0x40,0x40,0x00,0x0c,0x4e,0x0e, 0x00,0x06,0x00,0x01,'1','2' };
            uint8_t a[6];
            CHECK(rgd_transport_bt(mm, sizeof(mm), a) == -1);
            CHECK(rgd_transport_bt(mm, 5, a) == -1);
        }
    }
    /* Received-message list (parameter 7) carries 0x4E0E. */
    {
        const uint8_t p7[] = { 0x00,0x08,0x00,0x06, 0x4e,0x0e,0x52,0x00, 0x00,0x0a,0x00,0x07, 0x4e,0x0a,0x4e,0x0e,0x52,0x01 };
        CHECK(rgd_params_list_has(p7, sizeof(p7), 7, 0x4e0e));
        CHECK(!rgd_params_list_has(p7, 8, 7, 0x4e0e));        /* only in parameter 6 */
        CHECK(!rgd_params_list_has(p7, sizeof(p7), 7, 0x5200));
        CHECK(!rgd_params_list_has(p7, sizeof(p7) - 1, 7, 0x4e0e));  /* truncated */
    }
    printf("misc: ok\n");
}

/* ------------------------------------------------------------------------ */
#ifdef RGD_INTEGRATION
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>

typedef int (*builder_fn)(void *ctx, void *pkt);
typedef int (*addparam_fn)(void *ctx, void *pkt, uint16_t id, const void *data, size_t len);
typedef char *(*cfg_find_fn)(void *cfg, const char *section, const char *key);
typedef void *(*cli_connect_fn)(const char *path, int flags);
typedef void (*cli_disconnect_fn)(void *h);
typedef int (*cli_raw_fn)(void *h, const void *buf, size_t len);
void rgd_test_reset(void);
void rgd_test_feed(const uint8_t *buf, size_t n);
void rgd_test_pass(void);
int rgd_test_ident(builder_fn orig, addparam_fn add, void *ctx, void *pkt);
char *rgd_test_cfg(cfg_find_fn real, const char *section, const char *key);
void rgd_test_client(cli_connect_fn c, cli_disconnect_fn d, cli_raw_fn r);
int rgd_test_flags(int *accepted, int *append_on, unsigned long *starts, unsigned long *route_msgs);
int rgd_test_transport(int *on, int *round, unsigned long *ids, unsigned long *bad);
void rgd_test_set_transport_round(int on);

static int exists_in_dir(const char *name)
{
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", RGD_DIR, name);
    return access(path, F_OK) == 0;
}

static size_t read_in_dir(const char *name, char *buf, size_t cap)
{
    char path[256];
    FILE *f;
    size_t got = 0;
    snprintf(path, sizeof(path), "%s/%s", RGD_DIR, name);
    buf[0] = 0;
    if (!(f = fopen(path, "r"))) return 0;
    got = fread(buf, 1, cap - 1, f);
    buf[got] = 0;
    fclose(f);
    return got;
}

/* The driver packet: params base at +36 (u32), param length at +40 (u16). */
static uint8_t pkt_buf[1024];
static uint8_t pkt[64];
static uint8_t added[256];
static size_t added_len;
static int add_fail;

static int fake_builder(void *ctx, void *p)
{
    (void)ctx; (void)p;
    return 0;
}

static int fake_addparam(void *ctx, void *p, uint16_t id, const void *data, size_t len)
{
    (void)ctx; (void)p;
    if (add_fail || id != 0x1e || len > sizeof(added)) return -1;
    memcpy(added, data, len);
    added_len = len;
    return 0;
}

static char cfg_stock_value[32];
static char *fake_cfg(void *cfg, const char *s, const char *k)
{
    (void)cfg; (void)s; (void)k;
    return cfg_stock_value[0] ? cfg_stock_value : NULL;
}

static uint8_t sent[8][64];
static size_t sent_len[8];
static int nsent;
static int dummy_handle = 3;
static void *fake_connect(const char *path, int flags) { (void)flags; return strstr(path, "/ipod0") ? &dummy_handle : NULL; }
static void fake_disconnect(void *h) { (void)h; }
static int fake_raw(void *h, const void *buf, size_t len)
{
    (void)h;
    if (nsent < 8 && len <= 64) { memcpy(sent[nsent], buf, len); sent_len[nsent] = len; }
    nsent++;
    return 0;
}

static void feed_msg(uint8_t seq, const uint8_t *m, size_t n)
{
    uint8_t p[1024];
    size_t k = packet(p, 0x40, seq, 10, m, n);
    rgd_test_feed(p, k);
}

static size_t tlv(uint8_t *o, uint16_t id, const void *v, size_t n)
{
    o[0] = (uint8_t)((n + 4) >> 8); o[1] = (uint8_t)(n + 4); o[2] = (uint8_t)(id >> 8); o[3] = (uint8_t)id;
    memcpy(o + 4, v, n);
    return n + 4;
}

/* 0x4E0E with parameter 0 (Bluetooth) and 1 (USB). */
static size_t transport_msg(uint8_t *m, const char *bt)
{
    size_t b = 6;
    b += tlv(m + b, 0x0000, bt, strlen(bt) + 1);
    b += tlv(m + b, 0x0001, "00008101-000A1234", 18);
    m[0] = 0x40; m[1] = 0x40; m[2] = (uint8_t)(b >> 8); m[3] = (uint8_t)b; m[4] = 0x4e; m[5] = 0x0e;
    return b;
}

static int read_frame(int fd, uint16_t *type, char *payload, size_t cap)
{
    uint8_t h[16];
    size_t got = 0, len;
    while (got < 16) { ssize_t r = recv(fd, h + got, 16 - got, 0); if (r <= 0) return -1; got += (size_t)r; }
    if (memcmp(h, "CPHB", 4) != 0) return -1;
    *type = (uint16_t)((h[8] << 8) | h[9]);
    len = ((size_t)h[12] << 24) | ((size_t)h[13] << 16) | ((size_t)h[14] << 8) | h[15];
    if (len >= cap) return -1;
    got = 0;
    while (got < len) { ssize_t r = recv(fd, payload + got, len - got, 0); if (r <= 0) return -1; got += (size_t)r; }
    payload[len] = 0;
    return 0;
}

static const uint8_t edzenis_component[82] = {
    0x00,0x06,0x00,0x00,0x00,0x10, 0x00,0x22,0x00,0x01,
    'R','o','u','t','e','G','u','i','d','a','n','c','e','D','i','s','p','l','a','y','C','o','m','p','o','n','e','n','t',0,
    0x00,0x06,0x00,0x02,0x01,0x00, 0x00,0x06,0x00,0x03,0x01,0x00, 0x00,0x06,0x00,0x04,0x01,0x00,
    0x00,0x06,0x00,0x05,0x01,0x00, 0x00,0x06,0x00,0x06,0x00,0x06, 0x00,0x06,0x00,0x07,0x01,0x00,
    0x00,0x06,0x00,0x08,0x00,0x06
};

static void test_integration(void)
{
    uint8_t m[512];
    size_t n;
    int acc, app, lfd, cfd = -1, one = 1, i, saw_route = 0;
    unsigned long starts, route;
    struct sockaddr_in a;
    char payload[8192];
    uint16_t type;
    uint32_t base32;

    lfd = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(19810);
    a.sin_addr.s_addr = htonl(0x7f000001u);
    CHECK(bind(lfd, (struct sockaddr *)&a, sizeof(a)) == 0);
    listen(lfd, 1);

    {
        char dev[256];
        FILE *d;
        snprintf(dev, sizeof(dev), "%s/ipod0", RGD_DIR);
        d = fopen(dev, "w");
        if (d) fclose(d);
    }
    rgd_test_reset();
    rgd_test_client(fake_connect, fake_disconnect, fake_raw);

    /* [ident] lists */
    cfg_stock_value[0] = 0;
    CHECK(strcmp(rgd_test_cfg(fake_cfg, "ident", "recvmsgs"), "0x4e0e,0x5201,0x5202,0x5204") == 0);
    CHECK(strcmp(rgd_test_cfg(fake_cfg, "ident", "sendmsgs"), "0x5200,0x5203") == 0);
    CHECK(rgd_test_cfg(fake_cfg, "ident", "other") == NULL);
    CHECK(rgd_test_cfg(fake_cfg, "location", "recvmsgs") == NULL);
    strcpy(cfg_stock_value, "0x4e0a");
    CHECK(strcmp(rgd_test_cfg(fake_cfg, "ident", "sendmsgs"), "0x4e0a,0x5200,0x5203") == 0);
    CHECK(strcmp(rgd_test_cfg(fake_cfg, "ident", "recvmsgs"), "0x4e0a,0x4e0e,0x5201,0x5202,0x5204") == 0);
    cfg_stock_value[0] = 0;

    /* StartIdentification, then the builder appends the component. */
    feed_msg(1, m, msg(m, 0x1d00, 0));
    base32 = 0;
    memset(pkt, 0, sizeof(pkt));
    (void)base32;
    /* params so far: one component with ID 0x0010 (forces 0x0011) */
    {
        const uint8_t c[] = { 0x00,0x0a,0x00,0x16, 0x00,0x06,0x00,0x00,0x00,0x10 };
        uintptr_t b = (uintptr_t)pkt_buf;
        memcpy(pkt_buf + 6, c, sizeof(c));
        if (sizeof(uintptr_t) == 4) {
            memcpy(pkt + 36, &b, 4);
            pkt[40] = sizeof(c); pkt[41] = 0;
        }
    }
    added_len = 0;
    CHECK(rgd_test_ident(fake_builder, fake_addparam, NULL, pkt) == 0);
    if (sizeof(uintptr_t) == 4) {
        CHECK(added_len == 82 && added[5] == 0x11 && memcmp(added + 6, edzenis_component + 6, 76) == 0);
    } else {
        /* 64-bit host: no packet parameters visible, so ID 0x0010. */
        CHECK(added_len == 82 && memcmp(added, edzenis_component, 82) == 0);
    }
    /* A failing append keeps the stock rc and appends nothing. */
    add_fail = 1;
    CHECK(rgd_test_ident(fake_builder, fake_addparam, NULL, pkt) == 0);
    add_fail = 0;

    /* Accepted: client on our /dev/ipod0, 0x5200 on the next tick. */
    feed_msg(2, m, msg(m, 0x1d02, 0));
    for (i = 0; i < 12 && nsent == 0; i++) { rgd_test_pass(); usleep(100000); }
    CHECK(rgd_test_flags(&acc, &app, &starts, &route) == 1 && acc == 1 && app == 1);
    CHECK(nsent >= 1);
    {
        const uint8_t start[] = { 0x40,0x40,0x00,0x18,0x52,0x00, 0x00,0x06,0x00,0x00,0x00,0x00,
                                  0x00,0x04,0x00,0x01, 0x00,0x04,0x00,0x02, 0x00,0x04,0x00,0x03 };
        CHECK(sent_len[0] == sizeof(start));
        CHECK(memcmp(sent[0], start, 10) == 0 && memcmp(sent[0] + 12, start + 12, 12) == 0);
        CHECK(sent[0][11] == added[5]);
    }

    /* RouteGuidanceUpdate: state active, a road (never logged), distances. */
    {
        uint8_t body[256];
        size_t b = 0;
        uint16_t comp = (uint16_t)((added[4] << 8) | added[5]);
        uint8_t cid[2] = { (uint8_t)(comp >> 8), (uint8_t)comp }, st = 1, ms = 1;
        uint8_t dist[4] = { 0, 0, 0x13, 0x88 }, units = 1;
        uint8_t list[2] = { 0, 0 };
        b += tlv(body + b, 0x0000, cid, 2);
        b += tlv(body + b, 0x0001, &st, 1);
        b += tlv(body + b, 0x0002, &ms, 1);
        b += tlv(body + b, 0x0003, "Secret Road", 12);
        b += tlv(body + b, 0x0007, dist, 4);
        b += tlv(body + b, 0x0009, &units, 1);
        b += tlv(body + b, 0x000D, list, 2);
        n = 6 + b;
        m[0] = 0x40; m[1] = 0x40; m[2] = (uint8_t)(n >> 8); m[3] = (uint8_t)n; m[4] = 0x52; m[5] = 0x01;
        memcpy(m + 6, body, b);
        feed_msg(3, m, n);
    }
    for (i = 0; i < 30; i++) {
        rgd_test_pass();
        if (cfd < 0) {
            struct timeval tv = { 0, 100000 };
            fd_set r;
            FD_ZERO(&r); FD_SET(lfd, &r);
            if (select(lfd + 1, &r, NULL, NULL, &tv) == 1) cfd = accept(lfd, NULL, NULL);
        } else {
            struct timeval tv = { 0, 200000 };
            setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            while (read_frame(cfd, &type, payload, sizeof(payload)) == 0) {
                if (type == 0x0001) CHECK(strstr(payload, "proto:s:carplay_bus") != NULL);
                if (type == 0x0020 && strstr(payload, "route_state:n:1")) saw_route = 1;
            }
            if (saw_route) break;
        }
    }
    CHECK(cfd >= 0);
    CHECK(saw_route);
    CHECK(rgd_test_flags(&acc, &app, &starts, &route) == 1 && route >= 1);

    /* The log never holds the road name. */
    {
        char path[256], buf[65536];
        FILE *f;
        size_t got;
        snprintf(path, sizeof(path), "%s/rgd.log", RGD_DIR);
        f = fopen(path, "r");
        CHECK(f != NULL);
        if (f) {
            got = fread(buf, 1, sizeof(buf) - 1, f);
            buf[got] = 0;
            fclose(f);
            CHECK(strstr(buf, "Secret") == NULL);
            CHECK(strstr(buf, "appended") != NULL);
        }
    }

    /* 0x4E0E: the address goes to usb-phone; never to the log. */
    {
        char buf[256];
        unsigned long ids, bad;
        int on, round;
        feed_msg(6, m, transport_msg(m, "aa:bb:cc:dd:ee:0f"));
        for (i = 0; i < 10 && !exists_in_dir("usb-phone"); i++) { rgd_test_pass(); usleep(20000); }
        read_in_dir("usb-phone", buf, sizeof(buf));
        CHECK(strcmp(buf, "bt:AA:BB:CC:DD:EE:0F\n") == 0);
        CHECK(!exists_in_dir("usb-phone.new"));
        rgd_test_transport(&on, &round, &ids, &bad);
        CHECK(on == 1 && ids == 1 && bad == 0);
        /* Malformed: counted, the file is left as it is. */
        feed_msg(7, m, transport_msg(m, "not an address"));
        for (i = 0; i < 5; i++) { rgd_test_pass(); usleep(20000); }
        rgd_test_transport(&on, &round, &ids, &bad);
        CHECK(ids == 1 && bad == 1);
        read_in_dir("usb-phone", buf, sizeof(buf));
        CHECK(strcmp(buf, "bt:AA:BB:CC:DD:EE:0F\n") == 0);
        {
            char log[65536];
            read_in_dir("rgd.log", log, sizeof(log));
            CHECK(strstr(log, "USB phone: Bluetooth address received") != NULL);
            CHECK(strstr(log, "AA:BB") == NULL && strstr(log, "aa:bb") == NULL && strstr(log, "8101") == NULL);
        }
    }

    /* Switch off (the HMI closes its socket and stops listening), a new
     * maneuver meanwhile, switch on: the add-on reconnects by itself and the
     * first update frame holds the whole current state. */
    {
        int got = 0, saw_hello = 0;
        close(cfd);
        cfd = -1;
        close(lfd);
        for (i = 0; i < 10; i++) { rgd_test_pass(); usleep(20000); }
        {
            uint8_t body[256];
            size_t b = 0;
            uint16_t comp = (uint16_t)((added[4] << 8) | added[5]);
            uint8_t cid[2] = { (uint8_t)(comp >> 8), (uint8_t)comp }, st = 1, ms = 1;
            uint8_t dist[4] = { 0, 0, 0x07, 0xd0 }, units = 1;
            uint8_t list[2] = { 0, 0 };
            b += tlv(body + b, 0x0000, cid, 2);
            b += tlv(body + b, 0x0001, &st, 1);
            b += tlv(body + b, 0x0002, &ms, 1);
            b += tlv(body + b, 0x0007, dist, 4);
            b += tlv(body + b, 0x0009, &units, 1);
            b += tlv(body + b, 0x000D, list, 2);
            n = 6 + b;
            m[0] = 0x40; m[1] = 0x40; m[2] = (uint8_t)(n >> 8); m[3] = (uint8_t)n; m[4] = 0x52; m[5] = 0x01;
            memcpy(m + 6, body, b);
            feed_msg(8, m, n);
        }
        for (i = 0; i < 10; i++) { rgd_test_pass(); usleep(50000); }   /* refused: dropped, no crash */
        lfd = socket(AF_INET, SOCK_STREAM, 0);
        setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        CHECK(bind(lfd, (struct sockaddr *)&a, sizeof(a)) == 0);
        listen(lfd, 1);
        for (i = 0; i < 150 && !got; i++) {               /* backoff is at most 10 s */
            rgd_test_pass();
            if (cfd < 0) {
                struct timeval tv = { 0, 100000 };
                fd_set r;
                FD_ZERO(&r); FD_SET(lfd, &r);
                if (select(lfd + 1, &r, NULL, NULL, &tv) == 1) cfd = accept(lfd, NULL, NULL);
            } else {
                struct timeval tv = { 0, 200000 };
                setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
                while (read_frame(cfd, &type, payload, sizeof(payload)) == 0) {
                    if (type == 0x0001) saw_hello = 1;
                    if (type == 0x0020) {
                        CHECK(saw_hello);
                        CHECK(strstr(payload, "route_state:n:1") != NULL);
                        CHECK(strstr(payload, "maneuver_list") != NULL);
                        got = 1;
                        break;
                    }
                }
            }
        }
        CHECK(got);
    }

    /* New identification cycle, rejected with the component: route guidance
     * off, 0x4E0E stays. */
    feed_msg(4, m, msg(m, 0x1d00, 0));
    CHECK(rgd_test_ident(fake_builder, fake_addparam, NULL, pkt) == 0);
    feed_msg(5, m, msg(m, 0x1d03, 0));
    rgd_test_pass();
    CHECK(rgd_test_flags(&acc, &app, &starts, &route) >= 0 && app == 0);
    {
        char path[256];
        snprintf(path, sizeof(path), "%s/rgd.rejected", RGD_DIR);
        CHECK(access(path, F_OK) == 0);
    }
    CHECK(!exists_in_dir("usb-phone"));                 /* a new plug-in drops the old address */
    added_len = 0;
    CHECK(rgd_test_ident(fake_builder, fake_addparam, NULL, pkt) == 0 && added_len == 0);
    cfg_stock_value[0] = 0;
    CHECK(strcmp(rgd_test_cfg(fake_cfg, "ident", "recvmsgs"), "0x4e0e") == 0);
    CHECK(rgd_test_cfg(fake_cfg, "ident", "sendmsgs") == NULL);
    CHECK(!exists_in_dir("usbid.rejected"));

    /* Accepted without route guidance: 0x4E0E still works. */
    feed_msg(9, m, msg(m, 0x1d02, 0));
    feed_msg(10, m, transport_msg(m, "11:22:33:44:55:66"));
    for (i = 0; i < 10 && !exists_in_dir("usb-phone"); i++) { rgd_test_pass(); usleep(20000); }
    {
        char buf[64];
        read_in_dir("usb-phone", buf, sizeof(buf));
        CHECK(strcmp(buf, "bt:11:22:33:44:55:66\n") == 0);
    }

    /* Rejected again with 0x4E0E in the list: fully stock. */
    feed_msg(11, m, msg(m, 0x1d00, 0));
    CHECK(rgd_test_ident(fake_builder, fake_addparam, NULL, pkt) == 0);
    rgd_test_set_transport_round(1);   /* parameter 7 is not visible to a 64-bit host */
    feed_msg(12, m, msg(m, 0x1d03, 0));
    for (i = 0; i < 5; i++) { rgd_test_pass(); usleep(20000); }
    {
        int on, round;
        unsigned long ids, bad;
        rgd_test_transport(&on, &round, &ids, &bad);
        CHECK(on == 0);
    }
    CHECK(exists_in_dir("usbid.rejected"));
    CHECK(!exists_in_dir("usb-phone"));
    CHECK(rgd_test_cfg(fake_cfg, "ident", "recvmsgs") == NULL);
    CHECK(rgd_test_cfg(fake_cfg, "ident", "sendmsgs") == NULL);

    if (cfd >= 0) close(cfd);
    close(lfd);
    printf("integration: ok\n");
}
#endif

int main(int argc, char **argv)
{
    const char *re = argc > 1 ? argv[1] : NULL;
    test_link();
    test_link_splits();
    test_link_boundaries();
    test_misc();
    if (re) {
        test_image(re, "cn");
        test_image(re, "us");
    }
#ifdef RGD_INTEGRATION
    test_integration();
#endif
    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    printf("all ok\n");
    return 0;
}
