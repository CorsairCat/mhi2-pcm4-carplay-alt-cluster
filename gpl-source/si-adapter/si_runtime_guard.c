#include "si_runtime_guard.h"
#include "si_protocol.h"
#include <string.h>

#define SI_ELF_BASE 0x00100000u

static struct si_cave_header g_cave_hdr;
static int g_cave_valid;

static int pointer_ok(uint32_t p) { return p >= 0x10000u && p < 0xffffe000u && !(p & 3u); }

static uint32_t rd32(const unsigned char *b) {
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
           ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}
static uint16_t rd16(const unsigned char *b) {
    return (uint16_t)b[0] | ((uint16_t)b[1] << 8);
}

static int read_word(si_read_memory read_memory, void *ctx, uint32_t va, uint32_t *value) {
    unsigned char b[4];
    if (!pointer_ok(va) || !read_memory(ctx, va, b, sizeof(b))) return 0;
    *value = rd32(b);
    return 1;
}

static uint32_t ieee_crc32(const unsigned char *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static int in_code(uint32_t va, uint32_t lo, uint32_t hi) {
    return (va & 3u) == 0 && va >= lo && va + 4u <= hi;
}

static int in_range(uint32_t va, uint32_t lo, uint32_t hi) {
    return (va & 3u) == 0 && va >= lo && va + 4u <= hi;
}

const struct si_cave_header *si_guard_header(void) {
    return g_cave_valid ? &g_cave_hdr : NULL;
}

/* Listener vtable byte offset of the connect method, and the number of virtual
 * slots of FakeConnectJob. Neither is the same on every train (US/ER/JP P5087:
 * 0x18 and 5; CN K1004 and P1404: 0x10 and 6), so both come from the SI image. */
static uint32_t g_dispatch_off;
static uint32_t g_job_slots;

uint32_t si_guard_dispatch_offset(void) { return g_cave_valid ? g_dispatch_off : 0u; }
uint32_t si_guard_job_slots(void) { return g_cave_valid ? g_job_slots : 0u; }

/* FakeConnectJob::execute is slot 2. The graft replaces its first 12 bytes; the
 * native call to the listener at +0x18 is untouched and names the slot:
 *   ldr r3,[r0,#4]   listener vptr
 *   add r2,r4,#32    job method
 *   add r0,r0,#4     listener this
 *   ldr r1,[r4,#28]  device
 *   ldr r3,[r3,#off] connect method
 *   blx r3 */
static int native_job_layout(si_read_memory read_memory, void *ctx,
                             const struct si_cave_header *hdr, uint32_t rx_lo, uint32_t rx_hi,
                             uint32_t *dispatch_off, uint32_t *job_slots) {
    uint32_t slot[SI_MAX_JOB_SLOTS + 1u], call[6], count = 0;
    if (!read_memory(ctx, hdr->job_vtable, slot, sizeof(slot))) return 0;
    while (count <= SI_MAX_JOB_SLOTS && in_code(slot[count], rx_lo, rx_hi)) ++count;
    if (count < SI_MIN_JOB_SLOTS || count > SI_MAX_JOB_SLOTS ||
        slot[1] != hdr->job_delete || rx_hi - slot[2] < 0x30u ||
        !read_memory(ctx, slot[2] + 0x18u, call, sizeof(call))) return 0;
    if (call[0] != 0xe5903004u || call[1] != 0xe2842020u || call[2] != 0xe2800004u ||
        call[3] != 0xe594101cu || (call[4] & 0xfffff000u) != 0xe5933000u ||
        call[5] != 0xe12fff33u) return 0;
    uint32_t off = call[4] & 0xfffu;
    if (!off || (off & 3u) || off > 0x40u) return 0;
    *dispatch_off = off;
    *job_slots = count;
    return 1;
}

/* 0.7.16: the patcher's iAP1 trigger trampoline is the only code in the cave
 * that loads adapter slot +32 (ldr r12,[r12,#32]). Trampolines start at +0x100. */
static int g_iap1_hook;
static int cave_iap1_hook(si_read_memory read_memory, void *ctx, uint32_t cave_va) {
    uint32_t words[64];
    for (uint32_t off = 0x100u; off < 0x1000u; off += (uint32_t)sizeof(words)) {
        if (!read_memory(ctx, cave_va + off, words, sizeof(words))) return 0;
        for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); ++i)
            if (words[i] == (0xe59cc000u | SI_SLOT_OFF_IAP1)) return 1;
    }
    return 0;
}
int si_guard_iap1_hook(void) { return g_cave_valid && g_iap1_hook; }

static int pcm4_mu1476_header(const struct si_cave_header *h) {
    return h->controller_ptr == 0x1c7c90u && h->record_ctor == 0x16ae90u &&
           h->connect_fn == 0x1679ccu && h->publish == 0x1851e8u;
}

/* ER K5126_1 / MU1394 (5.51.6 SR1): the MU1476 controller code relinked;
 * only the data segment moved (controller pointer 0x60 lower). Same object
 * layout, call chain and publish call site as MU1476. */
static int pcm4_mu1394_header(const struct si_cave_header *h) {
    return h->controller_ptr == 0x1c7c30u && h->record_ctor == 0x16ae90u &&
           h->connect_fn == 0x1679ccu && h->publish == 0x1851e8u;
}

static int pcm4_mu0815_header(const struct si_cave_header *h) {
    return h->controller_ptr == 0x1c6770u && h->record_ctor == 0x169e40u &&
           h->connect_fn == 0x1669e8u && h->publish == 0x1842e0u;
}

/* MU0816 (train P0816, seen on a JP-market unit; 5.49.12 SR3): the MU0815 SI relinked; the controller
 * code, its call sites and the data sit at the CN addresses + 8. Same object
 * layout and the same stopped-byte test (kick 0x17f968), so the CN state-18
 * release applies. */
static int pcm4_mu0816_header(const struct si_cave_header *h) {
    return h->controller_ptr == 0x1c6778u && h->record_ctor == 0x169e48u &&
           h->connect_fn == 0x1669f0u && h->publish == 0x1842e8u;
}

/* MU1101 (train P1101, seen on a CN-market unit; 5.51.6 SR1): the MU1394 SI relinked; controller code,
 * call sites and data at the ER addresses + 8. MU1476 object layout and the
 * US word test at +88 (kick 0x1808e8): no state-18 release. */
static int pcm4_mu1101_header(const struct si_cave_header *h) {
    return h->controller_ptr == 0x1c7c40u && h->record_ctor == 0x16ae98u &&
           h->connect_fn == 0x1679d4u && h->publish == 0x1851f0u;
}

/* MU1302 (train P1302, seen on a CN-market unit; 5.51.6 SR1): the MU1101 SI relinked; controller
 * code, call sites and data at the MU1101 addresses + 8 (ER + 16). MU1476
 * object layout and the US word test at +88 (kick 0x1808f0): no state-18
 * release. */
static int pcm4_mu1302_header(const struct si_cave_header *h) {
    return h->controller_ptr == 0x1c7c48u && h->record_ctor == 0x16aea0u &&
           h->connect_fn == 0x1679dcu && h->publish == 0x1851f8u;
}

/* MU0818 (train P0818, seen on a CN-market unit; 5.49.12 SR3): the MU0815 SI
 * with functions reordered in the low text; controller code and call sites at
 * the MU0815 addresses, data 8 bytes lower (controller pointer 0x1c6768). Same
 * object layout, publish site and stopped-byte test (kick 0x17f960, callback
 * 0x180078), so the CN state-18 release applies. */
static int pcm4_mu0818_header(const struct si_cave_header *h) {
    return h->controller_ptr == 0x1c6768u && h->record_ctor == 0x169e40u &&
           h->connect_fn == 0x1669e8u && h->publish == 0x1842e0u;
}

/* The CN family (MU0815, MU0816, MU0818): CN publish site and stopped-byte polarity. */
static int pcm4_cn_family_header(const struct si_cave_header *h) {
    return pcm4_mu0815_header(h) || pcm4_mu0816_header(h) || pcm4_mu0818_header(h);
}

static int pcm4_any_header(const struct si_cave_header *h) {
    return pcm4_cn_family_header(h) || pcm4_mu1476_header(h) || pcm4_mu1394_header(h) ||
           pcm4_mu1101_header(h) || pcm4_mu1302_header(h);
}

static int pcm4_publish_layout(si_read_memory read_memory, void *ctx, int cn, uint32_t shift) {
    uint32_t expected[] = {0xe5940c44u, 0xe2841e23u, 0xe3a02001u,
                           cn ? 0xeb0075ebu : 0xeb0075b4u};
    uint32_t code[sizeof(expected) / sizeof(expected[0])];
    uint32_t site = (cn ? 0x166b20u : 0x167b04u) + shift;
    return read_memory(ctx, site, code, sizeof(code)) && !memcmp(code, expected, sizeof(code));
}

int si_guard_candidate(si_read_memory read_memory, void *ctx) {
    unsigned char ehdr[52];
    unsigned char phbuf[32];
    struct si_cave_header hdr;
    uint32_t rx_lo = 0, rx_hi = 0, rw_lo = 0, rw_hi = 0, cave_va = 0;
    int found_cave = 0;

    if (!read_memory) return 0;
    if (!read_memory(ctx, SI_ELF_BASE, ehdr, sizeof(ehdr))) return 0;
    if (ehdr[0] != 0x7fu || ehdr[1] != 'E' || ehdr[2] != 'L' || ehdr[3] != 'F' ||
        ehdr[4] != 1u || ehdr[5] != 1u) return 0;

    uint32_t phoff = rd32(ehdr + 28);
    uint16_t phentsize = rd16(ehdr + 42);
    uint16_t phnum = rd16(ehdr + 44);
    if (phentsize != 32u || phnum < 3u || phnum > 16u || phoff > 0x4000u) return 0;

    for (uint16_t i = 0; i < phnum; ++i) {
        if (!read_memory(ctx, SI_ELF_BASE + phoff + (uint32_t)i * 32u, phbuf, 32u))
            return 0;
        uint32_t p_type = rd32(phbuf + 0);
        uint32_t p_vaddr = rd32(phbuf + 8);
        uint32_t p_filesz = rd32(phbuf + 16);
        uint32_t p_memsz = rd32(phbuf + 20);
        uint32_t p_flags = rd32(phbuf + 24);
        if (p_type != 1u) continue; /* PT_LOAD */
        if ((p_flags & 1u) && p_vaddr == SI_ELF_BASE) {
            rx_lo = p_vaddr;
            rx_hi = p_vaddr + p_filesz;
        } else if ((p_flags & 1u) && p_memsz == 4096u && p_filesz == 4096u) {
            uint32_t sig = 0;
            if (read_word(read_memory, ctx, p_vaddr, &sig) && sig == SI_HOOK_MAGIC_SIG) {
                if (found_cave) return 0; /* must be unique */
                found_cave = 1;
                cave_va = p_vaddr;
            }
        } else if ((p_flags & 2u) && !(p_flags & 1u)) {
            rw_lo = p_vaddr;
            rw_hi = p_vaddr + p_memsz;
        }
    }

    if (!found_cave || !rx_lo || !rw_lo) return 0;
    if (!read_memory(ctx, cave_va, &hdr, sizeof(hdr))) return 0;
    if (hdr.magic != SI_HOOK_MAGIC_SIG ||
        hdr.abi_version != SI_HOOK_ABI_VER ||
        hdr.header_size != (uint32_t)sizeof(hdr) ||
        hdr.cave_va != cave_va) return 0;

    struct si_cave_header copy = hdr;
    copy.crc32 = 0u;
    if (ieee_crc32((const unsigned char *)&copy, sizeof(copy)) != hdr.crc32) return 0;

    /* Validate every resolved address lies within the expected executable segment. */
    if (!in_range(hdr.root_va, rw_lo, rw_hi) ||
        !in_range(hdr.controller_ptr, rw_lo, rw_hi) ||
        !in_range(hdr.registration_array, rw_lo, rw_hi) ||
        !in_range(hdr.job_vtable, rw_lo, rw_hi)) return 0;

    const uint32_t code_addrs[] = {
        hdr.listener_dispatch, hdr.job_alloc, hdr.job_enqueue, hdr.job_delete,
        hdr.publish, hdr.string_set_plt, hdr.string_dtor_plt, hdr.record_ctor,
        hdr.upsert, hdr.upsert_commit, hdr.remove_phone, hdr.connect_fn,
        hdr.get_state, hdr.ev_ctors[0], hdr.ev_ctors[1], hdr.ev_ctors[2],
        hdr.ev_ctors[3], hdr.ev_ctors[4], hdr.enum_conv, hdr.handler_event,
        hdr.handler_kick, hdr.chk_app_dev, hdr.chk_app_ok, hdr.chk_dev_app,
    };
    for (size_t i = 0; i < sizeof(code_addrs) / sizeof(code_addrs[0]); ++i) {
        if (!in_code(code_addrs[i], rx_lo, rx_hi)) return 0;
    }

    uint32_t root = 0;
    if (!read_word(read_memory, ctx, hdr.root_va, &root) || root != 0u) return 0;

    uint32_t dispatch_off = 0, job_slots = 0;
    if (!native_job_layout(read_memory, ctx, &hdr, rx_lo, rx_hi, &dispatch_off, &job_slots))
        return 0;
    /* The image is immutable: a later check that reads another layout is a failure. */
    int iap1_hook = cave_iap1_hook(read_memory, ctx, cave_va);
    if (g_cave_valid && (dispatch_off != g_dispatch_off || job_slots != g_job_slots ||
                         iap1_hook != g_iap1_hook ||
                         memcmp(&hdr, &g_cave_hdr, sizeof(hdr)))) return 0;
    int cn = pcm4_cn_family_header(&hdr);
    uint32_t shift = pcm4_mu1302_header(&hdr) ? 16u :
                     (pcm4_mu0816_header(&hdr) || pcm4_mu1101_header(&hdr)) ? 8u : 0u;
    if (pcm4_any_header(&hdr) && !pcm4_publish_layout(read_memory, ctx, cn, shift))
        return 0;
    g_dispatch_off = dispatch_off;
    g_job_slots = job_slots;
    g_iap1_hook = iap1_hook;
    g_cave_hdr = hdr;
    g_cave_valid = 1;
    return 1;
}

int si_guard_is_pcm4(void) {
    return g_cave_valid && pcm4_any_header(&g_cave_hdr);
}

/* CN K0816 / MU0815 SI only. Its handler kick sends event 19 only when the
 * stopped byte (+88) is non-zero and its child-stopped callback (0x180078)
 * sets that byte to 1. US MU1476 has the opposite test (0x180ab0: skip only
 * when the word is 1; callback 0x180ff8 stores 2), so reset_jobs never wedges
 * state 18 there and writing 1 would block the event: the A17/A20r5 release
 * is CN only. MU0816 is the MU0815 SI relinked (kick 0x17f968, same byte test
 * and callback 0x180080), so it counts as MU0815 here, as does MU0818
 * (MU0815 addresses, kick 0x17f960); MU1101 is
 * the US-family SI and does not. */
int si_guard_is_pcm4_mu0815(void) {
    return g_cave_valid && pcm4_cn_family_header(&g_cave_hdr);
}

uint32_t si_guard_controller_impl_offset(void) {
    return si_guard_is_pcm4() ? SI_PCM4_MU1476_CONTROLLER_IMPL_OFF
                                    : SI_CONTROLLER_IMPL_OFF;
}

int si_guard_ready(si_read_memory read_memory, void *ctx,
                   struct si_ready_snapshot *snapshot) {
    uint32_t c, impl, state, listener, vt, dispatch, again;
    if (!read_memory || !snapshot || !g_cave_valid) return 0;
    memset(snapshot, 0, sizeof(*snapshot));
    const uint32_t impl_off = si_guard_controller_impl_offset();
    const uint32_t ctrl_ptr = g_cave_hdr.controller_ptr;
    const uint32_t reg_arr = g_cave_hdr.registration_array;
    const uint32_t exp_disp = g_cave_hdr.listener_dispatch;
    if (!read_word(read_memory, ctx, ctrl_ptr, &c) || !pointer_ok(c) ||
        !read_word(read_memory, ctx, c + impl_off, &impl) || !pointer_ok(impl) ||
        !read_word(read_memory, ctx, impl + SI_IMPL_STATE_OFF, &state) || state != 0 ||
        !read_word(read_memory, ctx, reg_arr + 4u * SI_VA_CTRL_AO_ID, &listener) ||
        !pointer_ok(listener) || listener != c + 0xd8u ||
        !read_word(read_memory, ctx, listener + 4u, &vt) || !pointer_ok(vt) ||
        !read_word(read_memory, ctx, vt + g_dispatch_off, &dispatch) || dispatch != exp_disp ||
        !read_word(read_memory, ctx, ctrl_ptr, &again) || again != c ||
        !read_word(read_memory, ctx, c + impl_off, &again) || again != impl ||
        !read_word(read_memory, ctx, reg_arr + 4u * SI_VA_CTRL_AO_ID, &again) || again != listener ||
        !read_word(read_memory, ctx, impl + SI_IMPL_STATE_OFF, &again) || again != 0) return 0;
    snapshot->controller = c;
    snapshot->impl = impl;
    snapshot->listener = listener;
    return 1;
}
