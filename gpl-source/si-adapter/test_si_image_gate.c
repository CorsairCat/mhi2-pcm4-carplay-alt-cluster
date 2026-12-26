/* Host test: si_guard_candidate() on real patched SI images (file-backed
 * memory: PT_LOAD file bytes, zero-filled memsz tail), then the region gate. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "si_runtime_guard.c"
struct img { unsigned char *b; size_t n; uint32_t ph[16][8]; int np; };
static int rd(void *ctx, uint32_t va, void *out, size_t len) {
    struct img *m = ctx; unsigned char *o = out;
    for (size_t k = 0; k < len; ++k) {
        uint32_t a = va + (uint32_t)k; int ok = 0;
        for (int i = 0; i < m->np; ++i) {
            uint32_t *p = m->ph[i];
            if (p[0] != 1u || a < p[2] || a >= p[2] + p[5]) continue;
            uint32_t d = a - p[2];
            o[k] = d < p[4] ? m->b[p[1] + d] : 0; ok = 1; break;
        }
        if (!ok) return 0;
    }
    return 1;
}
static int load(const char *path, struct img *m) {
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); m->n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    m->b = malloc(m->n); if (fread(m->b, 1, m->n, f) != m->n) return 0; fclose(f);
    uint32_t phoff; uint16_t phnum; memcpy(&phoff, m->b + 28, 4); memcpy(&phnum, m->b + 44, 2);
    m->np = phnum; for (int i = 0; i < phnum; ++i) memcpy(m->ph[i], m->b + phoff + 32u * (uint32_t)i, 32);
    return 1;
}
int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        const char *eq = strchr(argv[i], '='); char label[16] = {0};
        memcpy(label, argv[i], (size_t)(eq - argv[i]) < 15 ? (size_t)(eq - argv[i]) : 15);
        struct img m; memset(&m, 0, sizeof m); assert(load(eq + 1, &m));
        g_cave_valid = 0;
        int ok = si_guard_candidate(rd, &m);
        printf("%-6s candidate=%d pcm4=%d mu0815=%d impl_off=0x%x dispatch=0x%x slots=%u ctrl=0x%x iap1_hook=%d\n", label, ok,
               si_guard_is_pcm4(), si_guard_is_pcm4_mu0815(), (unsigned)si_guard_controller_impl_offset(),
               (unsigned)g_dispatch_off, (unsigned)g_job_slots, (unsigned)g_cave_hdr.controller_ptr,
               si_guard_iap1_hook());
        free(m.b);
    }
    return 0;
}
