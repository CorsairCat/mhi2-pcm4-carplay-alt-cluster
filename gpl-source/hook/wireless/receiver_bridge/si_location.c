/* MU1316 native CNMEAProvider -> CIAP2ServiceJob_SendGPSData boundary.
 * Preserve the actual vehicle position service and its native queue. Only
 * the final delivery switches from USB/Cinemo to the admitted iAP2 daemon. */
#include "si_guard.h"
#include "dio_symbols.h"
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static uint32_t word(const void *p,unsigned n){return *(const uint32_t *)((const char *)p+n);}
static void send_location(void *self,const void *shared) {
    (void)self;struct si_binding b=si_environment();
    if(!b.valid||!b.enabled||b.parent!=(uint32_t)getppid()||!shared||!word(shared,0)||!word(shared,4))return;
    const void *vector=(const void *)(uintptr_t)word(shared,4);
    unsigned count=word(vector,0);const char *items=(const char *)(uintptr_t)word(vector,4);
    if(!items||count>16)return;
    int (*deliver)(const char *,size_t)=dlsym(RTLD_DEFAULT,"wireless_iap2_nmea");
    if(!deliver)return;
    for(unsigned i=0;i<count;++i) {
        const void *entry=items+i*12;
        if(!word(entry,0)||!word(entry,4))continue;
        const void *string=(const void *)(uintptr_t)word(entry,4);
        unsigned length=word(string,8);if(!length||length>160)continue;
        const char *data=(const char *)string+12;
        if((word(string,4)>>16)&1) {
            const void *storage=(const void *)(uintptr_t)word(string,12);
            if(!storage)continue;
            data=(const char *)(uintptr_t)word(storage,0);
        }
        if(data)(void)deliver(data,length);
    }
}
/* MU0815 NMEA is already ASCII. The native utf8() conversion returns a
 * C++ object in caller-provided storage, so its entry point cannot be
 * called as const char *(*)(const void *). Read the original byte span
 * while the native job still owns the UnicodeString8 object. */
static const char *cn_nmea_bytes(const void *string, size_t *size) {
    const unsigned char *bytes = string;
    if (!bytes) return NULL;
    unsigned length = word(bytes, 8);
    if (length < 10 || length > 160) return NULL;
    if (bytes[6] & 1u) {
        const void *shared = (const void *)(uintptr_t)word(bytes, 12);
        if (!shared) return NULL;
        bytes = (const unsigned char *)(uintptr_t)word(shared, 0);
    } else {
        /* Inline storage ends at the field at +28. */
        if (length > 16) return NULL;
        bytes += 12;
    }
    if (!bytes || bytes[0] != '$') return NULL;
    *size = length;
    return (const char *)bytes;
}
static void consume_cn_location(void *self, const void *string) {
    (void)self;
    (void)string;
}
static void send_cn_location(void *self, const void *string) {
    (void)self;
    struct si_binding binding = si_environment();
    if (!binding.valid || !binding.enabled || binding.parent != (uint32_t)getppid())
        return;
    size_t size;
    const char *bytes = cn_nmea_bytes(string, &size);
    if (!bytes) return;
    int (*deliver)(const char *, size_t) = dlsym(RTLD_DEFAULT, "wireless_iap2_nmea");
    if (deliver && deliver(bytes, size) == 1) {
        static int reported;
        if (__sync_bool_compare_and_swap(&reported, 0, 1))
            fprintf(stderr, "[dio-timing] pid=%ld CN vehicle GPS sample queued\n", (long)getpid());
    }
}
/* dio_manager takes utf8()'s address, so its dynamic symbol carries a
 * canonical PLT address and dlsym(RTLD_DEFAULT) returns that stub inside the
 * executable, not libutil's code. Resolve through libutil's own handle and
 * accept the entry only if the loader places it inside libutil.so. */
static const char *cn_util_utf8(void) {
    static const char *const names[] = {
        "libutil.so", "/eso/lib/libutil.so", "/mnt/app/eso/lib/libutil.so",
    };
    const char *symbol = "_ZNK4util14UnicodeString84utf8Ev";
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        void *module = dlopen(names[i], RTLD_NOLOAD | RTLD_LAZY);
        if (!module) continue;
        const char *entry = dlsym(module, symbol);
        Dl_info info;
        const char *base = NULL;
        if (entry && dladdr((void *)entry, &info) && info.dli_fname) {
            base = strrchr(info.dli_fname, '/');
            base = base ? base + 1 : info.dli_fname;
        }
        /* The module stays referenced for the process lifetime, like the
         * vehicle job that hands us its strings. */
        if (base && !strcmp(base, "libutil.so"))
            return entry;
        dlclose(module);
    }
    return NULL;
}
static int cn_location_layout_matches(void) {
    /* Exact MU0815 util code at utf8()+0x44 reads the storage discriminator,
     * inline offset, and the two heap-pointer loads. Never execute utf8(). */
    const uint32_t layout[] = {
        0xe5d43006u, 0xe3130001u, 0x00847007u, 0x1594300cu,
        0x0287700cu, 0x15933000u, 0x10837007u,
    };
    const char *utf8 = cn_util_utf8();
    if (!utf8) {
        fprintf(stderr, "[dio-timing] pid=%ld GPS layout guard: utf8 symbol unavailable\n", (long)getpid());
        return 0;
    }
    if ((uintptr_t)utf8 & 3u) {
        fprintf(stderr, "[dio-timing] pid=%ld GPS layout guard: unaligned utf8 entry\n", (long)getpid());
        return 0;
    }
    for (unsigned i = 0; i < sizeof(layout) / sizeof(layout[0]); ++i) {
        const unsigned offset = 0x44 + 4 * i;
        if (word(utf8, offset) != layout[i]) {
            fprintf(stderr, "[dio-timing] pid=%ld GPS layout guard: utf8 word mismatch at +0x%x\n",
                    (long)getpid(), offset);
            return 0;
        }
    }
    return 1;
}
static void send_location_base4(void *self,const void *value){send_location((char *)self-4,value);}
int si_location_install(void) {
    const struct dio_symbols *syms=dio_symbols();
    if(!syms)return 0;
    volatile uint32_t *primary=(volatile uint32_t *)(uintptr_t)syms->si_loc_primary_slot;
    volatile uint32_t *secondary=(volatile uint32_t *)(uintptr_t)syms->si_loc_secondary_slot;
    const int cn = syms->manager_new_size == 0x310u;
    const int cn_forwarding = cn && cn_location_layout_matches();
    void (*cn_hook)(void *, const void *) = cn_forwarding ? send_cn_location : consume_cn_location;
    uint32_t primary_hook = (uint32_t)(uintptr_t)(cn ? cn_hook : send_location);
    uint32_t secondary_hook = (uint32_t)(uintptr_t)(cn ? cn_hook : send_location_base4);
    if (*primary == primary_hook && *secondary == secondary_hook) return 1;
    if(*primary!=syms->si_loc_primary_fn||*secondary!=syms->si_loc_secondary_fn)return 0;
    *primary = primary_hook;
    *secondary = secondary_hook;
    __sync_synchronize();
    if (cn)
        fprintf(stderr, "[dio-timing] pid=%ld CN wireless vehicle GPS forwarding %s\n",
                (long)getpid(), cn_forwarding ? "using verified byte layout" : "disabled");
    else
        fputs("[dio-si] native vehicle NMEA delivery installed\n", stderr);
    return 1;
}
