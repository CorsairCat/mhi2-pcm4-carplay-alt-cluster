/* Wired route guidance (r5): pure helpers. See pcm4_iap2_rgd_core.h. */
#include "pcm4_iap2_rgd_core.h"

#include <stdio.h>
#include <string.h>

static const rgd_profile_t profiles[] = {
    {
        "mu0815",   /* also MU0816, MU0818 (driver 7149a3e7) */
        739925u,
        0x000a9af0u, 0x000ace80u, 0x000a98e0u, 0x000a98fcu, 0x00027e7cu,
        0x0002518cu, 0x000ae30cu, 0x000251bcu, 0x000ae36cu,
        0x00025154u, 0x000ae288u,
    },
    {
        "mu1476",   /* also MU1022, MU1101, MU1302, MU1394, MU1502 (driver 7b9a1a6b) */
        740261u,
        0x000a9c40u, 0x000acfd0u, 0x000a9a34u, 0x000a9a50u, 0x00027fd0u,
        0x000252e0u, 0x000ae45cu, 0x00025310u, 0x000ae4bcu,
        0x000252a8u, 0x000ae3d8u,
    },
};

size_t rgd_profile_count(void) { return sizeof(profiles) / sizeof(profiles[0]); }
const rgd_profile_t *rgd_profile_at(size_t i) { return i < rgd_profile_count() ? &profiles[i] : NULL; }

const rgd_profile_t *rgd_profile_by_size(uint32_t size)
{
    size_t i;
    for (i = 0; i < rgd_profile_count(); i++)
        if (profiles[i].driver_size == size) return &profiles[i];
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
    /* 0.8.2: group 0x4E, 11 stock records; 0x4E01 BluetoothComponentInformation
     * (flags 17) and 0x4E0A DeviceLanguageUpdate (flags 10) as anchors. */
    g = p->ctrl_table + 12u * RGD_DEVN_GROUP;
    if ((v = m->rd(m->u, base + g)) != base + p->g4e_name) return fail(why, why_len, "group 0x4e name", g, v - base);
    if ((v = m->rd(m->u, base + g + 4)) != base + p->g4e_msgs) return fail(why, why_len, "group 0x4e messages", g + 4, v - base);
    if ((v = m->rd(m->u, base + g + 8)) != RGD_DEVN_STOCK_COUNT) return fail(why, why_len, "group 0x4e count", g + 8, v);
    if ((v = m->rd(m->u, base + p->g4e_msgs + 12u * 1u + 4u)) != 17u) return fail(why, why_len, "0x4e01 flags", p->g4e_msgs + 16, v);
    if ((v = m->rd(m->u, base + p->g4e_msgs + 12u * 10u + 4u)) != 10u) return fail(why, why_len, "0x4e0a flags", p->g4e_msgs + 124, v);
    out->devn = base + g;
    out->devn_msgs = base + p->g4e_msgs;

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
    uint32_t i;
    if (!m || !pl || !h || !pl->base) return -1;
    if (!h->ident_builder || !h->cfg_find || !h->memcpy_tap || !h->group_name || !h->group_msgs ||
        !h->devn_msgs || !h->transport_name)
        return -1;
    /* Re-read the words the plan saw: another writer means we stop. */
    if (m->rd(m->u, pl->ident_slot) != pl->orig_builder || m->rd(m->u, pl->group + 8) != 0u ||
        m->rd(m->u, pl->got_cfg) != pl->orig_cfg || m->rd(m->u, pl->devn + 4) != pl->devn_msgs ||
        m->rd(m->u, pl->devn + 8) != RGD_DEVN_STOCK_COUNT)
        return -1;

    if (put(m, pl->group, h->group_name) || put(m, pl->group + 4, h->group_msgs) ||
        put(m, pl->group + 8, RGD_GROUP_COUNT))
        goto undo;
    step = 1;
    /* Group 0x4E: the stock records, three empty ones, then 0x4E0E (receive,
     * no parameter table: the receive tap reads it). With the stock count the
     * copy reads exactly as the stock table, so the pointer goes first. */
    for (i = 0; i < 3u * RGD_DEVN_STOCK_COUNT; i++)
        if (put(m, h->devn_msgs + 4u * i, m->rd(m->u, pl->devn_msgs + 4u * i))) goto undo;
    for (; i < 3u * (RGD_DEVN_COUNT - 1u); i++)
        if (put(m, h->devn_msgs + 4u * i, 0u)) goto undo;
    if (put(m, h->devn_msgs + 4u * i, h->transport_name) || put(m, h->devn_msgs + 4u * i + 4u, 2u) ||
        put(m, h->devn_msgs + 4u * i + 8u, 0u))
        goto undo;
    if (put(m, pl->devn + 4, h->devn_msgs)) goto undo;
    step = 2;
    if (put(m, pl->devn + 8, RGD_DEVN_COUNT)) goto undo;
    step = 3;
    if (put(m, pl->ident_slot, h->ident_builder)) goto undo;
    step = 4;
    if (put(m, pl->got_cfg, h->cfg_find)) goto undo;
    step = 5;
    /* The tap is installed last; it only reads state set up before. A bound
     * memcpy may have replaced PLT0 since the plan: either value is fine, the
     * tap never calls the saved one. */
    if (put(m, pl->got_memcpy, h->memcpy_tap)) goto undo;
    return 5;

undo:
    if (step >= 5) m->wr(m->u, pl->got_cfg, pl->orig_cfg);
    if (step >= 4) m->wr(m->u, pl->ident_slot, pl->orig_builder);
    if (step >= 2) {
        m->wr(m->u, pl->devn + 8, RGD_DEVN_STOCK_COUNT);
        m->wr(m->u, pl->devn + 4, pl->devn_msgs);
    }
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
           msgid == RGD_MSG_IDENT_REJECTED || msgid == RGD_MSG_TRANSPORT_ID || (msgid >> 8) == RGD_GROUP;
}

void rgd_link_init(rgd_link_t *l)
{
    memset(l, 0, sizeof(*l));
    l->ctrl_session = -1;
}

enum { CONTROL_HEADER_SIZE = 6 };

static int valid_header(const uint8_t *p)
{
    return p[0] == 0x40 && p[1] == 0x40 && be16(p + 2) >= CONTROL_HEADER_SIZE;
}

static void messages(rgd_link_t *l, uint8_t session, const uint8_t *p, size_t n, rgd_msg_cb cb, void *u)
{
    /* Only a complete StartIdentification header can select a control session. */
    if (session != l->ctrl_session) {
        if (n < CONTROL_HEADER_SIZE || !valid_header(p) || be16(p + 4) != RGD_MSG_IDENT_START) return;
        l->ctrl_session = session;
        l->asm_len = l->skip = 0;
    }

    while (n) {
        const uint8_t *m;
        size_t len, take;
        uint16_t id;
        int fragmented, wanted;
        if (l->skip) {
            take = n < l->skip ? n : l->skip;
            l->skip -= take;
            p += take;
            n -= take;
            continue;
        }

        /* Keep the header in the same buffer as the body. A packet can
         * finish one message and contain just the start of the next header. */
        if (l->asm_len < CONTROL_HEADER_SIZE && (l->asm_len || n < CONTROL_HEADER_SIZE)) {
            take = CONTROL_HEADER_SIZE - l->asm_len;
            if (take > n) take = n;
            memcpy(l->asm_buf + l->asm_len, p, take);
            l->asm_len += take;
            p += take;
            n -= take;
            if (l->asm_len < CONTROL_HEADER_SIZE) return;
        }
        m = l->asm_len ? l->asm_buf : p;
        if (!valid_header(m)) {
            l->asm_len = 0;
            return;
        }
        len = be16(m + 2);
        id = be16(m + 4);
        fragmented = l->asm_len || len > n;
        wanted = rgd_wanted(id);
        take = len - l->asm_len;
        if (!wanted || (fragmented && len > RGD_ASM_MAX)) {
            if (wanted) l->dropped++;
            l->skip = take;
            l->asm_len = 0;
            continue;
        }

        /* Whole messages go straight to the callback. For a continuation,
         * consume only the bytes still needed, then parse the same packet's tail. */
        if (fragmented) {
            if (take > n) take = n;
            memcpy(l->asm_buf + l->asm_len, p, take);
            l->asm_len += take;
            if (l->asm_len < len) return;
            m = l->asm_buf;
            l->asm_len = 0;
        }
        l->messages++;
        cb(u, id, m, len);
        p += take;
        n -= take;
    }
}

void rgd_link_feed(rgd_link_t *l, const uint8_t *buf, size_t n, rgd_msg_cb cb, void *u)
{
    while (n >= 9 && buf[0] == 0xff && buf[1] == 0x5a) {
        size_t plen = be16(buf + 2);
        uint8_t ctl = buf[4], seq = buf[5], session = buf[7];
        if (plen < 9 || plen > n) return;
        l->packets++;
        if (ctl & 0x10) { /* RST ends the session, including any partial message. */
            l->ctrl_session = -1;
            l->asm_len = l->skip = 0;
            l->have_last = 0;
        }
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

int rgd_params_list_has(const uint8_t *params, size_t len, uint16_t pid, uint16_t msgid)
{
    size_t off = 0, i;
    while (params && off + 4 <= len) {
        size_t tl = be16(params + off);
        if (tl < 4 || off + tl > len) return 0;
        if (be16(params + off + 2) == pid) {
            for (i = off + 4; i + 2 <= off + tl; i += 2)
                if (be16(params + i) == msgid) return 1;
        }
        off += tl;
    }
    return 0;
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

static int hexval(uint8_t ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

int rgd_transport_bt(const uint8_t *msg, size_t len, uint8_t out[6])
{
    size_t vlen = 0, i, digits = 0;
    const uint8_t *v = rgd_ident_param(msg, len, 0x0000, &vlen);
    uint8_t a[6] = { 0, 0, 0, 0, 0, 0 }, any = 0;
    int sep = 0;
    if (!v) return -1;
    for (i = 0; i < vlen; i++) {
        int x = hexval(v[i]);
        if (v[i] == 0) {
            for (i++; i < vlen; i++) if (v[i] != 0) return 1;
            break;
        }
        if (x < 0) {
            /* A separator only between two whole pairs. */
            if ((v[i] != ':' && v[i] != '-') || sep || digits == 0 || digits % 2 || digits == 12) return 1;
            sep = 1;
            continue;
        }
        sep = 0;
        if (digits == 12) return 1;
        a[digits / 2] = (uint8_t)((a[digits / 2] << 4) | (uint8_t)x);
        digits++;
    }
    if (digits != 12 || sep) return 1;
    for (i = 0; i < 6; i++) any |= a[i];
    if (!any) return 1;
    memcpy(out, a, 6);
    return 0;
}

void rgd_bus_header(uint8_t o[16], uint32_t seq, uint16_t type, uint8_t flags, uint32_t len)
{
    o[0] = 0x43; o[1] = 0x50; o[2] = 0x48; o[3] = 0x42;
    o[4] = (uint8_t)(seq >> 24); o[5] = (uint8_t)(seq >> 16); o[6] = (uint8_t)(seq >> 8); o[7] = (uint8_t)seq;
    o[8] = (uint8_t)(type >> 8); o[9] = (uint8_t)type;
    o[10] = flags; o[11] = 0;
    o[12] = (uint8_t)(len >> 24); o[13] = (uint8_t)(len >> 16); o[14] = (uint8_t)(len >> 8); o[15] = (uint8_t)len;
}
