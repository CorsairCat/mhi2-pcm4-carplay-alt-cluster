/* 0.7.15: bounded decode of the iPhone's telephony updates (iAP2 0x4158
 * CommunicationsUpdate, 0x4155 CallStateUpdate) for dio_telephony.c. Pure
 * functions only, so the host tests can include them. */
#ifndef MHI2Q_DIO_TELEPHONY_H
#define MHI2Q_DIO_TELEPHONY_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "now_playing.h"

#define TEL_TEXT_MAX 127u
#define TEL_CALLS_MAX 7u

/* Merged phone state; the iPhone sends one full update, then one-parameter
 * updates, and the native payload has no "present" flags. */
struct tel_phone {
    unsigned has_signal, has_registration, has_airplane, has_carrier;
    uint32_t signal, registration;
    unsigned airplane;
    char carrier[TEL_TEXT_MAX + 1];
};

/* One 0x4155 update: which fields it carried and their values. */
enum { TEL_NUMBER = 1u, TEL_NAME = 2u, TEL_STATUS = 4u, TEL_DIRECTION = 8u, TEL_UUID = 16u };
struct tel_call {
    unsigned mask;
    uint32_t state;      /* native: 0 disconnected, 1 active, 2 held, 3 connecting */
    uint32_t direction;  /* iAP2 = native: 0 unknown, 1 incoming, 2 outgoing */
    char number[TEL_TEXT_MAX + 1], name[TEL_TEXT_MAX + 1], uuid[TEL_TEXT_MAX + 1];
};

/* iAP2 CallStateUpdate status -> native call state (same as tel_hook):
 * 4 active -> 1, 5 held -> 2, 1 sending / 2 ringing / 3 connecting -> 3,
 * 0 disconnected / 6 disconnecting / other -> 0. */
static inline uint32_t tel_map_status(unsigned s) {
    switch (s) {
    case 4: return 1;
    case 5: return 2;
    case 1: case 2: case 3: return 3;
    default: return 0;
    }
}

static inline int tel_text(char *out, const uint8_t *p, size_t n) {
    if (n && p[n - 1] == 0) --n;
    if (n > TEL_TEXT_MAX) {                       /* long text is cut, not refused */
        n = TEL_TEXT_MAX;
        while (n && (p[n] & 0xc0) == 0x80) --n;   /* cut before a whole character */
    }
    return np_text(out, p, n);
}

/* Walk the parameters of a validated-length frame. Returns 0 on success. */
static inline int tel_header(const uint8_t *f, size_t len, unsigned msgid) {
    return !f || len < 6 || len > NP_FRAME_MAX || f[0] != 0x40 || f[1] != 0x40 ||
           np_be16(f + 2) != len || np_be16(f + 4) != msgid ? -1 : 0;
}

/* 0x4158: 0 signal (u8 0..5), 1 registration (u8 0..6), 2 airplane (bool),
 * 4 carrier (utf8). Other parameters are skipped. Merges into *phone and
 * returns 1 when a field changed, 0 when nothing changed, -1 on a bad frame
 * (then *phone is unchanged). */
static inline int tel_decode_phone(const uint8_t *f, size_t len, struct tel_phone *phone) {
    struct tel_phone next = *phone;
    if (tel_header(f, len, 0x4158)) return -1;
    for (size_t pos = 6; pos < len;) {
        if (len - pos < 4) return -1;
        size_t plen = np_be16(f + pos);
        unsigned id = np_be16(f + pos + 2);
        if (plen < 4 || plen > len - pos) return -1;
        const uint8_t *v = f + pos + 4;
        size_t vlen = plen - 4;
        switch (id) {
        case 0: if (vlen != 1) return -1; next.signal = v[0] > 5 ? 5 : v[0]; next.has_signal = 1; break;
        case 1: if (vlen != 1) return -1; next.registration = v[0] > 6 ? 0 : v[0]; next.has_registration = 1; break;
        case 2: if (vlen != 1) return -1; next.airplane = v[0] ? 1 : 0; next.has_airplane = 1; break;
        case 4: if (tel_text(next.carrier, v, vlen)) return -1; next.has_carrier = 1; break;
        default: break;
        }
        pos += plen;
    }
    int changed = memcmp(&next, phone, sizeof(next)) != 0;
    *phone = next;
    return changed;
}

/* 0x4155: 0 remote ID, 1 display name, 2 status, 3 direction, 4 call UUID.
 * Returns 0 and fills *call, or -1 on a bad frame. */
static inline int tel_decode_call(const uint8_t *f, size_t len, struct tel_call *call) {
    struct tel_call next;
    memset(&next, 0, sizeof(next));
    if (tel_header(f, len, 0x4155)) return -1;
    for (size_t pos = 6; pos < len;) {
        if (len - pos < 4) return -1;
        size_t plen = np_be16(f + pos);
        unsigned id = np_be16(f + pos + 2);
        if (plen < 4 || plen > len - pos) return -1;
        const uint8_t *v = f + pos + 4;
        size_t vlen = plen - 4;
        switch (id) {
        case 0: if (tel_text(next.number, v, vlen)) return -1; next.mask |= TEL_NUMBER; break;
        case 1: if (tel_text(next.name, v, vlen)) return -1; next.mask |= TEL_NAME; break;
        case 2: if (vlen != 1) return -1; next.state = tel_map_status(v[0]); next.mask |= TEL_STATUS; break;
        case 3: if (vlen != 1) return -1; next.direction = v[0] > 2 ? 0 : v[0]; next.mask |= TEL_DIRECTION; break;
        case 4: if (tel_text(next.uuid, v, vlen)) return -1; next.mask |= TEL_UUID; break;
        default: break;
        }
        pos += plen;
    }
    *call = next;
    return 0;
}

/* Key of a call: its UUID, or its number when it has no UUID. */
static inline const char *tel_key(const struct tel_call *c) {
    return (c->mask & TEL_UUID) && c->uuid[0] ? c->uuid :
           (c->mask & TEL_NUMBER) && c->number[0] ? c->number : NULL;
}

/* Merge an update into the table. Returns the slot index, or -1 when the
 * update has no key or the table is full. A state-0 call stays in its slot
 * (the caller sends it, then frees the slot). */
static inline int tel_merge_call(struct tel_call *table, unsigned *count, const struct tel_call *u) {
    const char *key = tel_key(u);
    unsigned i;
    if (!key) return -1;
    for (i = 0; i < *count; ++i) {
        const char *k = tel_key(&table[i]);
        if (k && strcmp(k, key) == 0) break;
    }
    if (i == *count) {
        if (*count >= TEL_CALLS_MAX) return -1;
        memset(&table[i], 0, sizeof(table[i]));
        ++*count;
    }
    struct tel_call *c = &table[i];
    if (u->mask & TEL_NUMBER) memcpy(c->number, u->number, sizeof(c->number));
    if (u->mask & TEL_NAME) memcpy(c->name, u->name, sizeof(c->name));
    if (u->mask & TEL_UUID) memcpy(c->uuid, u->uuid, sizeof(c->uuid));
    if (u->mask & TEL_STATUS) c->state = u->state;
    if (u->mask & TEL_DIRECTION) c->direction = u->direction;
    c->mask |= u->mask;
    return (int)i;
}

static inline void tel_drop_call(struct tel_call *table, unsigned *count, unsigned i) {
    if (i >= *count) return;
    memmove(&table[i], &table[i + 1], (*count - i - 1) * sizeof(table[0]));
    --*count;
}
#endif
