/* Wired route guidance (r5): pure helpers. See pcm4_iap2_rgd_core.h. */
#include "pcm4_iap2_rgd_core.h"

#include <stdio.h>
#include <string.h>

static const rgd_profile_t profiles[] = {
    {
        "mu0815",   /* until 0.7.4: "cn-k0816-mu0815" (log text only) */
        "7149a3e75b1b19e89021841759f420a6eced456b6c697a3dd1f0e436abea0b8c",
        "de99a7f4dd941589c6d5173b7601856275c4ea615229058ec84b8e3efa748d27",
        0x000a9af0u, 0x000ace80u, 0x000a98e0u, 0x000a98fcu, 0x00027e7cu,
        0x0002518cu, 0x000ae30cu, 0x000251bcu, 0x000ae36cu,
    },
    {
        "mu1476",   /* until 0.7.4: "us-mu1476" */
        "7b9a1a6beef7bc893bb5a824486f4ad5fc34912a0b894a6d24d171ab324a8cb7",
        "d5af4a342705bd7ac3498a080e24faf5702c6fc2960895f58aa2800268126464",
        0x000a9c40u, 0x000acfd0u, 0x000a9a34u, 0x000a9a50u, 0x00027fd0u,
        0x000252e0u, 0x000ae45cu, 0x00025310u, 0x000ae4bcu,
    },
};

size_t rgd_profile_count(void) { return sizeof(profiles) / sizeof(profiles[0]); }
const rgd_profile_t *rgd_profile_at(size_t i) { return i < rgd_profile_count() ? &profiles[i] : NULL; }

const rgd_profile_t *rgd_profile_by_driver(const char *sha)
{
    size_t i;
    if (!sha) return NULL;
    for (i = 0; i < rgd_profile_count(); i++)
        if (strcmp(profiles[i].driver_sha256, sha) == 0) return &profiles[i];
    return NULL;
}

const rgd_profile_t *rgd_profile_by_exe(const char *sha)
{
    size_t i;
    if (!sha) return NULL;
    for (i = 0; i < rgd_profile_count(); i++)
        if (strcmp(profiles[i].exe_sha256, sha) == 0) return &profiles[i];
    return NULL;
}

static int fail(char *why, size_t n, const char *what, uint32_t at, uint32_t got)
{
    if (why && n) snprintf(why, n, "%s at +0x%x is 0x%x", what, (unsigned)at, (unsigned)got);
    return -1;
}

static int in_plt(uint32_t base, uint32_t v)
{
    return v >= base + RGD_DRV_PLT_START && v < base + RGD_DRV_PLT_END;
}

int rgd_plan(const rgd_mem_t *m, uint32_t base, const rgd_profile_t *p,
             rgd_plan_t *out, char *why, size_t why_len)
{
    uint32_t a, v, g;
    if (!m || !p || !out || !base) return fail(why, why_len, "argument", 0, 0);
    memset(out, 0, sizeof(*out));

    a = p->ident_funcs + 8u * RGD_IDENT_LOC_INDEX;
    if ((v = m->rd(m->u, base + a)) != 0x16u) return fail(why, why_len, "ident id 22", a, v);
    if ((v = m->rd(m->u, base + a + 4)) != base + RGD_DRV_BUILDER_LOC) return fail(why, why_len, "ident builder 22", a + 4, v - base);
    a = p->ident_funcs + 8u * RGD_IDENT_HOOK_INDEX;
    if ((v = m->rd(m->u, base + a)) != 0x18u) return fail(why, why_len, "ident id 23", a, v);
    if ((v = m->rd(m->u, base + a + 4)) != base + RGD_DRV_BUILDER_LAST) return fail(why, why_len, "ident builder 23", a + 4, v - base);
    out->ident_slot = base + a + 4;
    out->orig_builder = v;

    g = p->ctrl_table + 12u * 0x50u;
    if ((v = m->rd(m->u, base + g)) != base + p->g50_name) return fail(why, why_len, "group 0x50 name", g, v - base);
    if ((v = m->rd(m->u, base + g + 4)) != base + p->g50_msgs) return fail(why, why_len, "group 0x50 messages", g + 4, v - base);
    if ((v = m->rd(m->u, base + g + 8)) != 4u) return fail(why, why_len, "group 0x50 count", g + 8, v);
    if ((v = m->rd(m->u, base + p->g50_msgs + 4)) != 1u) return fail(why, why_len, "0x5000 flags", p->g50_msgs + 4, v);
    if ((v = m->rd(m->u, base + p->g50_msgs + 16)) != 2u) return fail(why, why_len, "0x5001 flags", p->g50_msgs + 16, v);
    g = p->ctrl_table + 12u * 0x68u;
    if ((v = m->rd(m->u, base + g)) != base + p->g68_name) return fail(why, why_len, "group 0x68 name", g, v - base);
    if ((v = m->rd(m->u, base + g + 4)) != base + p->g68_msgs) return fail(why, why_len, "group 0x68 messages", g + 4, v - base);
    if ((v = m->rd(m->u, base + g + 8)) != 4u) return fail(why, why_len, "group 0x68 count", g + 8, v);
    g = p->ctrl_table + 12u * RGD_GROUP;
    if ((v = m->rd(m->u, base + g)) != 0u) return fail(why, why_len, "group 0x52 name", g, v);
    if ((v = m->rd(m->u, base + g + 4)) != 0u) return fail(why, why_len, "group 0x52 messages", g + 4, v);
    if ((v = m->rd(m->u, base + g + 8)) != 0u) return fail(why, why_len, "group 0x52 count", g + 8, v);
    out->group = base + g;

    /* GOT: lazy (still the driver's PLT0) or bound. ipod_cfg_find is defined in
     * mm-ipod, so bound means exactly its address there. */
    v = m->rd(m->u, base + p->got_cfg_find);
    if (!in_plt(base, v) && v != RGD_EXE_CFG_FIND) return fail(why, why_len, "GOT ipod_cfg_find", p->got_cfg_find, v);
    out->got_cfg = base + p->got_cfg_find;
    out->orig_cfg = v;
    v = m->rd(m->u, base + p->got_memcpy);
    if (v == 0u || (v >= base && v < base + RGD_DRV_PLT_START) ||
        (v >= base + RGD_DRV_PLT_END && v < base + p->ctrl_table + 0xc00u))
        return fail(why, why_len, "GOT memcpy", p->got_memcpy, v);
    out->got_memcpy = base + p->got_memcpy;
    out->orig_memcpy = v;

    out->base = base;
    out->addparam = base + RGD_DRV_ADDPARAM_BLOB;
    out->recv_ret = base + RGD_DRV_RECV_RET;
    if (why && why_len) why[0] = 0;
    return 0;
}

static int put(const rgd_mem_t *m, uint32_t at, uint32_t v)
{
    m->wr(m->u, at, v);
    return m->rd(m->u, at) == v ? 0 : -1;
}

int rgd_apply(const rgd_mem_t *m, const rgd_plan_t *pl, const rgd_hooks_t *h)
{
    int step = 0;
    if (!m || !pl || !h || !pl->base) return -1;
    if (!h->ident_builder || !h->cfg_find || !h->memcpy_tap || !h->group_name || !h->group_msgs) return -1;
    /* Re-read the words the plan saw: another writer means we stop. */
    if (m->rd(m->u, pl->ident_slot) != pl->orig_builder || m->rd(m->u, pl->group + 8) != 0u ||
        m->rd(m->u, pl->got_cfg) != pl->orig_cfg)
        return -1;

    if (put(m, pl->group, h->group_name) || put(m, pl->group + 4, h->group_msgs) ||
        put(m, pl->group + 8, RGD_GROUP_COUNT))
        goto undo;
    step = 1;
    if (put(m, pl->ident_slot, h->ident_builder)) goto undo;
    step = 2;
    if (put(m, pl->got_cfg, h->cfg_find)) goto undo;
    step = 3;
    /* The tap is installed last; it only reads state set up before. A bound
     * memcpy may have replaced PLT0 since the plan: either value is fine, the
     * tap never calls the saved one. */
    if (put(m, pl->got_memcpy, h->memcpy_tap)) goto undo;
    return 4;

undo:
    if (step >= 3) m->wr(m->u, pl->got_cfg, pl->orig_cfg);
    if (step >= 2) m->wr(m->u, pl->ident_slot, pl->orig_builder);
    m->wr(m->u, pl->group + 8, 0u);
    m->wr(m->u, pl->group + 4, 0u);
    m->wr(m->u, pl->group, 0u);
    return -1;
}

/* ------------------------------------------------------------------------ */

static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

int rgd_wanted(uint16_t msgid)
{
    return msgid == RGD_MSG_IDENT_START || msgid == RGD_MSG_IDENT_ACCEPTED ||
           msgid == RGD_MSG_IDENT_REJECTED || (msgid >> 8) == RGD_GROUP;
}

void rgd_link_init(rgd_link_t *l)
{
    memset(l, 0, sizeof(*l));
    l->ctrl_session = -1;
}

static void messages(rgd_link_t *l, uint8_t session, const uint8_t *p, size_t n, rgd_msg_cb cb, void *u)
{
    if (l->asm_need) {
        if ((int)session != l->ctrl_session) return;
        if (n > l->asm_need - l->asm_len) n = l->asm_need - l->asm_len;
        memcpy(l->asm_buf + l->asm_len, p, n);
        l->asm_len += n;
        if (l->asm_len == l->asm_need) {
            l->messages++;
            cb(u, l->asm_msgid, l->asm_buf, l->asm_len);
            l->asm_need = l->asm_len = 0;
        }
        return;
    }
    while (n >= 6 && p[0] == 0x40 && p[1] == 0x40) {
        size_t len = be16(p + 2);
        uint16_t id = be16(p + 4);
        if (len < 6) return;
        if (id == RGD_MSG_IDENT_START) l->ctrl_session = session;
        if (l->ctrl_session < 0 || (int)session != l->ctrl_session) return;
        if (len > n) {
            if (rgd_wanted(id) && len <= RGD_ASM_MAX) {
                memcpy(l->asm_buf, p, n);
                l->asm_len = n;
                l->asm_need = len;
                l->asm_msgid = id;
            } else if (rgd_wanted(id)) {
                l->dropped++;
            }
            return;
        }
        if (rgd_wanted(id)) {
            l->messages++;
            cb(u, id, p, len);
        }
        p += len;
        n -= len;
    }
}

void rgd_link_feed(rgd_link_t *l, const uint8_t *buf, size_t n, rgd_msg_cb cb, void *u)
{
    while (n >= 9 && buf[0] == 0xff && buf[1] == 0x5a) {
        size_t plen = be16(buf + 2);
        uint8_t ctl = buf[4], seq = buf[5], session = buf[7];
        if (plen < 9 || plen > n) return;
        l->packets++;
        /* SYN, RST, SLP and EAK packets carry no session data. */
        if (plen > 10 && !(ctl & 0xb8)) {
            int dup = l->have_last && l->last_seq == seq && l->last_session == session &&
                      l->last_len == plen;
            l->have_last = 1;
            l->last_seq = seq;
            l->last_session = session;
            l->last_len = (uint16_t)plen;
            if (!dup) messages(l, session, buf + 9, plen - 10, cb, u);
        }
        buf += plen;
        n -= plen;
    }
}

/* ------------------------------------------------------------------------ */

const char *rgd_cfg_merge(const char *stock, const char *ours, char *out, size_t cap)
{
    size_t a, b;
    if (!ours || !out || !cap) return stock;
    if (!stock || !*stock) {
        if (strlen(ours) + 1 > cap) return stock;
        strcpy(out, ours);
        return out;
    }
    a = strlen(stock);
    b = strlen(ours);
    if (a + 1 + b + 1 > cap) return stock;
    memcpy(out, stock, a);
    out[a] = ',';
    memcpy(out + a + 1, ours, b + 1);
    return out;
}

const uint8_t *rgd_ident_param(const uint8_t *msg, size_t len, uint16_t id, size_t *value_len)
{
    size_t off = 6;
    if (!msg || len < 6) return NULL;
    while (off + 4 <= len) {
        size_t tl = be16(msg + off);
        if (tl < 4 || off + tl > len) return NULL;
        if (be16(msg + off + 2) == id) {
            if (value_len) *value_len = tl - 4;
            return msg + off + 4;
        }
        off += tl;
    }
    return NULL;
}

uint16_t rgd_free_component_id(const uint8_t *params, size_t len, uint16_t preferred)
{
    uint16_t used[64];
    size_t nused = 0, off = 0, i;
    uint16_t id;
    while (params && off + 4 <= len && nused < 64) {
        size_t tl = be16(params + off);
        uint16_t pid = be16(params + off + 2);
        if (tl < 4 || off + tl > len) break;
        /* Components (0x0e and up) start with sub-parameter 0, a u16 ID. */
        if (pid >= 0x0e && tl >= 10 && be16(params + off + 4) == 6 && be16(params + off + 6) == 0)
            used[nused++] = be16(params + off + 8);
        off += tl;
    }
    for (id = preferred; id != 0xffff; id++) {
        for (i = 0; i < nused; i++) if (used[i] == id) break;
        if (i == nused) return id;
    }
    return preferred;
}

void rgd_bus_header(uint8_t o[16], uint32_t seq, uint16_t type, uint8_t flags, uint32_t len)
{
    o[0] = 0x43; o[1] = 0x50; o[2] = 0x48; o[3] = 0x42;
    o[4] = (uint8_t)(seq >> 24); o[5] = (uint8_t)(seq >> 16); o[6] = (uint8_t)(seq >> 8); o[7] = (uint8_t)seq;
    o[8] = (uint8_t)(type >> 8); o[9] = (uint8_t)type;
    o[10] = flags; o[11] = 0;
    o[12] = (uint8_t)(len >> 24); o[13] = (uint8_t)(len >> 16); o[14] = (uint8_t)(len >> 8); o[15] = (uint8_t)len;
}

/* ------------------------------------------------------------------------ */

static const uint32_t K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha_block(rgd_sha256_t *s, const uint8_t *b)
{
    uint32_t w[64], a, c, d, e, f, g, h, bb, t1, t2;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = ((uint32_t)b[4 * i] << 24) | ((uint32_t)b[4 * i + 1] << 16) | ((uint32_t)b[4 * i + 2] << 8) | b[4 * i + 3];
    for (i = 16; i < 64; i++)
        w[i] = (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10)) + w[i - 7] +
               (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 16];
    a = s->h[0]; bb = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; i++) {
        t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & bb) ^ (a & c) ^ (bb & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = bb; bb = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += bb; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

void rgd_sha256_init(rgd_sha256_t *s)
{
    static const uint32_t iv[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    memcpy(s->h, iv, sizeof(iv));
    s->n = 0;
    s->bl = 0;
}

void rgd_sha256_update(rgd_sha256_t *s, const void *data, size_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    s->n += n;
    while (n) {
        size_t k = 64 - s->bl;
        if (k > n) k = n;
        memcpy(s->b + s->bl, p, k);
        s->bl += k; p += k; n -= k;
        if (s->bl == 64) { sha_block(s, s->b); s->bl = 0; }
    }
}

void rgd_sha256_hex(rgd_sha256_t *s, char out[65])
{
    static const char hx[] = "0123456789abcdef";
    uint64_t bits = s->n * 8;
    uint8_t pad = 0x80, z = 0, len[8];
    int i;
    rgd_sha256_update(s, &pad, 1);
    while (s->bl != 56) rgd_sha256_update(s, &z, 1);
    for (i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    rgd_sha256_update(s, len, 8);
    for (i = 0; i < 32; i++) {
        uint8_t v = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i % 4)));
        out[2 * i] = hx[v >> 4];
        out[2 * i + 1] = hx[v & 15];
    }
    out[64] = 0;
}
