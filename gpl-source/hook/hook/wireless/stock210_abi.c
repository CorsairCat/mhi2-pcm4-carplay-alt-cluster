#define _GNU_SOURCE
#include "stock210_abi.h"
#include "stock210_fingerprint.h"
#include "pairing.h"
#include "../framework/ap_status.h"
#include <dlfcn.h>
#include <errno.h>
#include "stock210_profile.h"
#include "../framework/logging.h"
#include <stdio.h>
#include <string.h>
DEFINE_LOG_MODULE(W210ABI);

#define CP210_FP_COUNT (sizeof(cp210_fingerprints) / sizeof(cp210_fingerprints[0]))
static uintptr_t verified_base;
static uint32_t verified_callsite_srcvers;

/* The installer writes the unit's own addresses. They are the only source:
 * without a valid file the hook leaves the receiver alone. */
static int load_profile(struct cp210_profile *profile)
{
    char text[CP210_PROFILE_MAX_TEXT];
    size_t got;
    FILE *file = fopen(CP210_PROFILE_PATH, "rb");
    if (!file) {
        LOG_WARN(LOG_MODULE, "no %s: run the installer", CP210_PROFILE_PATH);
        return 0;
    }
    got = fread(text, 1, sizeof(text), file);
    if (got == sizeof(text) && fgetc(file) != EOF) got = sizeof(text) + 1;
    fclose(file);
    if (got > sizeof(text) || !cp210_profile_parse(text, got, CP210_FP_COUNT, profile)) {
        LOG_WARN(LOG_MODULE, "ignoring malformed %s", CP210_PROFILE_PATH);
        return 0;
    }
    return 1;
}

/* End of the loaded image's executable segment, read from its own ELF32
 * program headers, so a profile can never make the checks read unmapped memory. */
static uint32_t text_limit(uintptr_t base)
{
    const uint8_t *elf = (const uint8_t *)base;
    uint32_t phoff, limit = 0;
    uint16_t phentsize, phnum, i;
    if (memcmp(elf, "\177ELF\001\001", 6)) return 0;
    memcpy(&phoff, elf + 28, 4);
    memcpy(&phentsize, elf + 42, 2);
    memcpy(&phnum, elf + 44, 2);
    if (phentsize != 32 || !phnum || phnum > 16 || phoff > 0x1000) return 0;
    for (i = 0; i < phnum; ++i) {
        uint32_t type, vaddr, memsz, flags;
        const uint8_t *ph = elf + phoff + (uint32_t)i * 32;
        memcpy(&type, ph, 4);
        memcpy(&vaddr, ph + 8, 4);
        memcpy(&memsz, ph + 20, 4);
        memcpy(&flags, ph + 24, 4);
        if (type == 1 && (flags & 1) && memsz < CP210_PROFILE_ADDR_LIMIT &&
            vaddr < CP210_PROFILE_ADDR_LIMIT && vaddr + memsz > limit) limit = vaddr + memsz;
    }
    return limit;
}

/* The PCM4 Alt Screen hook (libpcm4-carplay.so, wired-proven) owns three of
 * these stock entries on CN: it replaces only their first 8 bytes with
 * `ldr pc,[pc,#-4]; .word replacement` and keeps the originals in its own
 * trampoline. Accept exactly that shape: the redirect opcode, a target inside a
 * module named libpcm4-carplay.so, and the remaining 8 pinned bytes intact.
 * Anything else (another owner, a different library, a changed body) is still
 * a layout mismatch. Only fp[0]/fp[1] are used as addresses; the rest is a
 * layout proof, and bytes 8..15 plus the PCM4 module identity preserve it. */
static int pcm4_redirect_matches(const uint8_t *live, const uint8_t pinned[16], size_t index)
{
    static const uint8_t ldr_pc[4] = { 0x04, 0xf0, 0x1f, 0xe5 };
    uint32_t target;
    Dl_info info;
    const char *name, *slash;
    if (memcmp(live, ldr_pc, 4) || memcmp(live + 8, pinned + 8, 8)) return 0;
    memcpy(&target, live + 4, 4);
    if (!target || !dladdr((void *)(uintptr_t)target, &info) || !info.dli_fname) return 0;
    name = info.dli_fname;
    slash = strrchr(name, '/');
    if (strcmp(slash ? slash + 1 : name, "libpcm4-carplay.so")) return 0;
    LOG_INFO(LOG_MODULE, "fingerprint %u: PCM4 Alt Screen entry redirect accepted",
             (unsigned)index);
    return 1;
}

/* Entry 0 is HTTPServerCreate and entry 1 the stock request handler; every
 * pinned prologue must be present and the srcvers return site must follow a BL. */
static int profile_matches(const struct cp210_profile *profile, uintptr_t base,
                           void *create, void *request)
{
    size_t i;
    uint32_t limit = text_limit(base);
    if (profile->count != CP210_FP_COUNT || limit < 16 ||
        profile->callsite_srcvers < 4 || profile->callsite_srcvers > limit ||
        (uintptr_t)create - base != profile->fp[0] ||
        (uintptr_t)request - base != profile->fp[1]) return 0;
    for (i = 0; i < CP210_FP_COUNT; ++i)
        if (profile->fp[i] > limit - 16 ||
            (memcmp((void *)(base + profile->fp[i]), cp210_fingerprints[i].bytes, 16) &&
             (i < 2 || !pcm4_redirect_matches((const uint8_t *)(base + profile->fp[i]),
                                              cp210_fingerprints[i].bytes, i)))) return 0;
    return ((const uint8_t *)(base + profile->callsite_srcvers - 4))[3] == 0xeb;
}

/* `offset` names a call site by its US/ER/JP address, used as an identifier only. */
int cp210_callsite(void *caller, uintptr_t offset)
{
    if (!verified_base || offset != CP210_REF_CALLSITE_SRCVERS) return 0;
    return (uintptr_t)caller == verified_base + verified_callsite_srcvers;
}

int cp210_matches(void *create, void *request)
{
    Dl_info info;
    struct cp210_profile profile;
    if (sizeof(void *) != 4 || !dladdr(create, &info) || !info.dli_fbase) return 0;
    uintptr_t base = (uintptr_t)info.dli_fbase;
    if (!load_profile(&profile)) return 0;
    if (!profile_matches(&profile, base, create, request)) {
        LOG_WARN(LOG_MODULE, "stock receiver layout not recognised (create=+%#lx request=+%#lx)",
                 (unsigned long)((uintptr_t)create - base), (unsigned long)((uintptr_t)request - base));
        return 0;
    }
    if (verified_base != base || verified_callsite_srcvers != profile.callsite_srcvers)
        LOG_INFO(LOG_MODULE, "stock receiver verified by installer profile (create=+%#lx)",
                 (unsigned long)profile.fp[0]);
    verified_callsite_srcvers = profile.callsite_srcvers;
    verified_base = base;
    return 1;
}

static int read_header(cp_pair_connection *pair, uint8_t *message)
{
    typedef int (*parse_fn)(void *);
    parse_fn parse = (parse_fn)dlsym(RTLD_NEXT, "HTTPHeader_Parse");
    uint8_t *header = message + CP210_MSG_HEADER;
    size_t used = cp210_get(message, CP210_MSG_HEADER_LENGTH), i, got;
    if (!parse || used > 8192) return kSizeErr;
    for (;;) {
        size_t end = 0;
        if (used >= 4 && header[0] == '$') end = 4;
        for (i = 0; !end && i + 1 < used; ++i) {
            if (header[i] == '\n' && header[i + 1] == '\n') end = i + 2;
            else if (i + 2 < used && header[i] == '\n' &&
                     header[i + 1] == '\r' && header[i + 2] == '\n') end = i + 3;
        }
        if (end) {
            cp210_set(message, CP210_MSG_HEADER_LENGTH, (uint32_t)end);
            int err = parse(header);
            if (err) return err;
            cp210_set(message, CP210_MSG_EXTRA_PTR, (uint32_t)(uintptr_t)(header + end));
            cp210_set(message, CP210_MSG_EXTRA_LENGTH, (uint32_t)(used - end));
            return 0;
        }
        if (used == 8192) return kSizeErr;
        size_t extra = cp210_get(message, CP210_MSG_EXTRA_LENGTH);
        if (extra) {
            if (extra > 8192 - used) return kSizeErr;
            memmove(header + used, cp210_ptr(message, CP210_MSG_EXTRA_PTR), extra);
            cp210_set(message, CP210_MSG_EXTRA_LENGTH, 0);
            got = extra;
        } else {
            got = 0;
            int err = cp_pair_read(pair, header + used, 8192 - used, &got);
            if (err) return err;
            if (!got) return kConnectionErr;
        }
        used += got;
        cp210_set(message, CP210_MSG_HEADER_LENGTH, (uint32_t)used);
    }
}

int cp210_read_message(cp_pair_connection *pair, void *opaque)
{
    typedef int (*length_fn)(void *, size_t);
    uint8_t *message = opaque;
    size_t size, used, extra, got = 0;
    int err;
    if (!message[CP210_MSG_HEADER_READ]) {
        err = read_header(pair, message);
        if (err) return err;
        size = cp210_get(message, CP210_MSG_CONTENT_LENGTH);
        if (cp210_get(message, CP210_MSG_CONTENT_LENGTH + 4) ||
            size > cp210_get(message, CP210_MSG_BODY_LIMIT)) return kSizeErr;
        length_fn set_length = (length_fn)dlsym(RTLD_NEXT, "HTTPMessageSetBodyLength");
        if (!set_length) return kBadReferenceErr;
        err = set_length(message, size);
        if (err) return err;
        message[CP210_MSG_HEADER_READ] = 1;
    }
    size = cp210_get(message, CP210_MSG_BODY_LENGTH);
    used = cp210_get(message, CP210_MSG_BODY_OFFSET);
    if (used > size) return kSizeErr;
    extra = cp210_get(message, CP210_MSG_EXTRA_LENGTH);
    if (extra) {
        size_t take = extra < size - used ? extra : size - used;
        uint8_t *p = cp210_ptr(message, CP210_MSG_EXTRA_PTR);
        memmove((uint8_t *)cp210_ptr(message, CP210_MSG_BODY_PTR) + used, p, take);
        used += take;
        cp210_set(message, CP210_MSG_EXTRA_PTR, (uint32_t)(uintptr_t)(p + take));
        cp210_set(message, CP210_MSG_EXTRA_LENGTH, (uint32_t)(extra - take));
        cp210_set(message, CP210_MSG_BODY_OFFSET, (uint32_t)used);
    }
    if (used == size) return 0;
    err = cp_pair_read(pair, (uint8_t *)cp210_ptr(message, CP210_MSG_BODY_PTR) + used, size - used, &got);
    used += got;
    cp210_set(message, CP210_MSG_BODY_OFFSET, (uint32_t)used);
    return err ? err : (used == size ? 0 : EWOULDBLOCK);
}
