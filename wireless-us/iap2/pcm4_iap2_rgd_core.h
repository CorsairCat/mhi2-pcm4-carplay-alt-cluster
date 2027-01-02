/*
 * Wired route guidance (r5): the pure part of libpcm4-iap2-rgd.so.
 *
 * Everything here works on 32-bit target addresses through an accessor, so the
 * host tests can run the exact checks and patch plan against the real driver
 * images loaded at a fake base. Nothing here allocates, locks or does I/O.
 */
#ifndef PCM4_IAP2_RGD_CORE_H
#define PCM4_IAP2_RGD_CORE_H

#include <stddef.h>
#include <stdint.h>

/* Code offsets shared by the CN and US ipod-drvr-iap2.so (same instructions). */
#define RGD_DRV_ADDPARAM_BLOB   0x0001e2c4u  /* packet_addparam_blob(ctx, pkt, id, data, len) */
#define RGD_DRV_RECV_RET        0x000125e8u  /* return of memcpy(pkt->buf, rx, len) in link_get_transport_data */
#define RGD_DRV_BUILDER_LOC     0x0000cb70u  /* identification builder, parameter 0x16 */
#define RGD_DRV_BUILDER_LAST    0x0000abf8u  /* identification builder, parameter 0x18 (last entry) */
#define RGD_DRV_PLT_START       0x000048e4u
#define RGD_DRV_PLT_END         (0x000048e4u + 0x470u)
#define RGD_IDENT_ENTRIES       24u
#define RGD_IDENT_LOC_INDEX     22u
#define RGD_IDENT_HOOK_INDEX    23u
#define RGD_GROUP               0x52u
#define RGD_GROUP_COUNT         5u
/* 0.8.2: group 0x4E (Device Notifications & Bluetooth Status Notifications)
 * has 11 stock records (0x4E00..0x4E0A); ours adds 0x4E0E at index 14. */
#define RGD_DEVN_GROUP          0x4eu
#define RGD_DEVN_STOCK_COUNT    11u
#define RGD_DEVN_COUNT          15u

/* mm-ipod (non-PIE, loaded at 0x100000; the same layout and size in CN and US). */
#define RGD_EXE_CFG_FIND        0x00102f10u  /* ipod_cfg_find(cfg, section, key) */
#define RGD_EXE_SIZE            40297u

/* The control message IDs this module consumes. */
#define RGD_MSG_IDENT_START     0x1d00u
#define RGD_MSG_IDENT_ACCEPTED  0x1d02u
#define RGD_MSG_IDENT_REJECTED  0x1d03u
#define RGD_MSG_TRANSPORT_ID    0x4e0eu  /* DeviceTransportIdentifierNotification */

/* Declared in [ident] by the ipod_cfg_find wrapper (never in iap2.cfg). */
#define RGD_RECV_MSGS           "0x5201,0x5202,0x5204"
#define RGD_SEND_MSGS           "0x5200,0x5203"
#define RGD_RECV_TRANSPORT      "0x4e0e"

/* 0.8.2: a profile is chosen by the driver's file size (the boot identity
 * check has already matched the firmware's files); every word the patch
 * touches or relies on is then checked by rgd_plan. */
typedef struct {
    const char *name;
    uint32_t driver_size;           /* ipod-drvr-iap2.so bytes */
    uint32_t ident_funcs;           /* ident_info_funcs: 24 x {u32 id, builder} */
    uint32_t ctrl_table;            /* iap2_ctrl_msg_table: 12-byte group records */
    uint32_t got_cfg_find;          /* driver GOT slot of ipod_cfg_find */
    uint32_t got_memcpy;            /* driver GOT slot of memcpy */
    uint32_t ipod_module;           /* exported data symbol, base cross-check */
    uint32_t g50_name, g50_msgs;    /* stock Now Playing group record */
    uint32_t g68_name, g68_msgs;    /* stock group 0x68 record */
    uint32_t g4e_name, g4e_msgs;    /* stock group 0x4E record */
} rgd_profile_t;

const rgd_profile_t *rgd_profile_by_size(uint32_t driver_size);
size_t rgd_profile_count(void);
const rgd_profile_t *rgd_profile_at(size_t i);

typedef struct {
    uint32_t (*rd)(void *u, uint32_t addr);
    void (*wr)(void *u, uint32_t addr, uint32_t value);
    void *u;
} rgd_mem_t;

typedef struct {
    uint32_t base;
    uint32_t ident_slot;            /* address of entry 23's builder pointer */
    uint32_t orig_builder;
    uint32_t group;                 /* address of group 0x52's record */
    uint32_t devn;                  /* address of group 0x4E's record */
    uint32_t devn_msgs;             /* its stock message records */
    uint32_t got_cfg, orig_cfg;
    uint32_t got_memcpy, orig_memcpy;
    uint32_t addparam;
    uint32_t recv_ret;
} rgd_plan_t;

typedef struct {
    uint32_t ident_builder;         /* our wrapper */
    uint32_t cfg_find;              /* our wrapper */
    uint32_t memcpy_tap;            /* our wrapper */
    uint32_t group_name;            /* "Route Guidance" */
    uint32_t group_msgs;            /* writable 5 x 12-byte message records */
    uint32_t devn_msgs;             /* writable 15 x 12-byte records (group 0x4E) */
    uint32_t transport_name;        /* "DeviceTransportIdentifierNotification" */
} rgd_hooks_t;

/* 0 when every word the patch touches or relies on is the stock value; else -1
 * with a short reason. */
int rgd_plan(const rgd_mem_t *m, uint32_t base, const rgd_profile_t *p,
             rgd_plan_t *out, char *why, size_t why_len);

/* Patches in a safe order (group 0x52 record with its count last, group 0x4E:
 * its stock records copied into ours, then the pointer, then the count;
 * identification slot, ipod_cfg_find slot, memcpy slot last) and reads each
 * word back. Returns the number of slots patched (5) or -1; on -1 every slot
 * it changed is restored. */
int rgd_apply(const rgd_mem_t *m, const rgd_plan_t *pl, const rgd_hooks_t *h);

/* ------------------------------------------------------------------------ */
/* Link layer: one memcpy at RGD_DRV_RECV_RET copies one or more link packets. */

#define RGD_ASM_MAX 16384u

typedef void (*rgd_msg_cb)(void *u, uint16_t msgid, const uint8_t *msg, size_t len);

typedef struct {
    int ctrl_session;               /* -1 until StartIdentification is seen */
    int have_last;
    uint8_t last_seq, last_session;
    uint16_t last_len;
    size_t asm_len;                 /* buffered control bytes, including a partial header */
    size_t skip;                    /* remaining bytes of a filtered or oversized message */
    uint8_t asm_buf[RGD_ASM_MAX];
    unsigned long packets, messages, dropped;
} rgd_link_t;

void rgd_link_init(rgd_link_t *l);
/* Feeds the bytes the driver copied; calls cb for every whole control message
 * whose ID rgd_wanted() accepts. */
void rgd_link_feed(rgd_link_t *l, const uint8_t *buf, size_t n, rgd_msg_cb cb, void *u);
int rgd_wanted(uint16_t msgid);

/* ------------------------------------------------------------------------ */

/* The [ident] value ipod_cfg_find should return: ours alone when the config
 * has none, the stock list plus ours when both fit in cap, else stock. */
const char *rgd_cfg_merge(const char *stock, const char *ours, char *out, size_t cap);

/* Finds parameter `id` in an identification message (6-byte header) and
 * returns its value (after the 4-byte TLV header). */
const uint8_t *rgd_ident_param(const uint8_t *msg, size_t len, uint16_t id, size_t *value_len);

/* 1 when identification parameter `pid` in [params, params+len) is a list of
 * u16 message IDs that contains `msgid` (6: sent by the accessory, 7: received
 * from the device). */
int rgd_params_list_has(const uint8_t *params, size_t len, uint16_t pid, uint16_t msgid);

/* Component identifiers (sub-parameter 0) already used by the parameters in
 * [params, params+len); returns the first free ID from `preferred` upward. */
uint16_t rgd_free_component_id(const uint8_t *params, size_t len, uint16_t preferred);

/* 0x4E0E: parameter 0 (BluetoothTransportIdentifier, UTF-8). Returns 0 and
 * the six bytes when it holds 12 hex digits (':' or '-' allowed between
 * pairs, a trailing NUL allowed), -1 when the parameter is absent, 1 when it
 * is present but not an address. */
int rgd_transport_bt(const uint8_t *msg, size_t len, uint8_t out[6]);

/* CPHB bus header (bus_protocol.h): magic, seq, type, flags, length. */
void rgd_bus_header(uint8_t out[16], uint32_t seq, uint16_t type, uint8_t flags, uint32_t len);


#endif
