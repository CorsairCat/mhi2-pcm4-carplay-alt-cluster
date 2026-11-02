#define _GNU_SOURCE
#include "pcm4_arm_hook.h"
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <stdlib.h>
#if (defined(__arm__) && defined(__QNXNTO__)) || defined(PCM4_ARM_HOOK_TEST)
#include "pcm4_trace.h"
#include <sys/mman.h>
#include <unistd.h>
static int write_entry(struct pcm4_arm_hook *h,int restore)
{
    long size;uintptr_t page;uint32_t words[2],observed[2],expected[2];int cloned=0;
    if(!h || !h->entry || !h->replacement || !h->trampoline ||
       ((uintptr_t)h->entry&3) || ((uintptr_t)h->replacement&3) ||
       h->installed!=(restore?1u:0u))return -1;
    size=sysconf(_SC_PAGESIZE);
    if(size<8 || ((unsigned long)size&((unsigned long)size-1)))return -1;
    page=(uintptr_t)h->entry&~((uintptr_t)size-1);
    if(((uintptr_t)h->entry-page)+8>(uintptr_t)size)return -1;
    expected[0]=restore?0xe51ff004u:h->original[0];
    expected[1]=restore?(uint32_t)(uintptr_t)h->replacement:h->original[1];
    memcpy(observed,h->entry,8);
    /* Refuse to overwrite a changed entry, including another patch owner. */
    if(memcmp(observed,expected,8))return -1;
    if(mprotect((void *)page,(size_t)size,PROT_READ|PROT_WRITE)) {
        int error=errno;void *fixed;unsigned char *shadow;
        /* QNX can deny write access to file-backed text. Like Audi, clone the
         * already-relocated live page at the same address. Startup only: the
         * caller must not install while other threads execute these pages.
         * Snapshot the whole CURRENT page, including any earlier hook on it. */
        if(error!=EACCES && error!=EPERM)return -1;
        pcm4_trace("hook-page-rw-denied",restore,error);
        shadow=malloc((size_t)size);if(!shadow)return -1;
        memcpy(shadow,(void *)page,(size_t)size);
        fixed=mmap((void *)page,(size_t)size,PROT_READ|PROT_WRITE,
                   MAP_PRIVATE|MAP_ANON|MAP_FIXED,-1,0);
        if(fixed==MAP_FAILED) {
            error=errno;free(shadow);errno=error;return -1;
        }
        /* MAP_FIXED must return the exact address. An unexpected success is
         * not recoverable: the original mapping's state is then unknown. */
        if(fixed!=(void *)page)_exit(126);
        memcpy(fixed,shadow,(size_t)size);free(shadow);cloned=1;
    }
    words[0]=restore?h->original[0]:0xe51ff004u;
    words[1]=restore?h->original[1]:(uint32_t)(uintptr_t)h->replacement;
    memcpy(h->entry,words,8);
    /* A replacement mapping needs cache synchronization for the whole page. */
    if(cloned)__builtin___clear_cache((char *)page,(char *)page+size);
    else __builtin___clear_cache(h->entry,(char *)h->entry+8);
    /* Restore executable permissions before returning, including failure paths. */
    if(mprotect((void *)page,(size_t)size,PROT_READ|PROT_EXEC)) {
        pcm4_trace("hook-page-rx-fatal",restore,errno);_exit(126);
    }
    if(cloned)pcm4_trace("hook-page-cloned",restore,0);
    h->installed=restore?0u:1u;
    return 0;
}
#endif
int pcm4_arm_prepare(struct pcm4_arm_hook *h,void *entry,void *replacement,uint32_t a,uint32_t b)
{
#if (defined(__arm__) && defined(__QNXNTO__)) || defined(PCM4_ARM_HOOK_TEST)
    uint32_t words[2],*stub;
    if(!h || h->entry || h->trampoline || !entry || !replacement ||
       ((uintptr_t)entry&3) || ((uintptr_t)replacement&3))return -1;
    /* Copying PC-relative instructions into a stub requires relocation.
     * Accept only the position-independent pairs reviewed for this port. */
    if(!((a==0xe92d41f0u && b==0xe28050bcu) ||
         (a==0xe92d4ff0u && (b==0xe24dde4du || b==0xed2d8b02u || b==0xed2d8b04u || b==0xe1a06002u))))return -1;
    memcpy(words,entry,8);if(words[0]!=a || words[1]!=b)return -1;
    stub=mmap(NULL,16,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
    if(stub==MAP_FAILED)return -1;
    stub[0]=a;stub[1]=b;stub[2]=0xe51ff004u;stub[3]=(uint32_t)(uintptr_t)entry+8;
    __builtin___clear_cache((char *)stub,(char *)stub+16);
    if(mprotect(stub,16,PROT_READ|PROT_EXEC)){munmap(stub,16);return -1;}
    memset(h,0,sizeof(*h));h->entry=entry;h->replacement=replacement;h->trampoline=stub;
    h->original[0]=a;h->original[1]=b;return 0;
#else
    (void)h;(void)entry;(void)replacement;(void)a;(void)b;return -1;
#endif
}
int pcm4_arm_install(struct pcm4_arm_hook *h)
{
#if (defined(__arm__) && defined(__QNXNTO__)) || defined(PCM4_ARM_HOOK_TEST)
    return write_entry(h,0);
#else
    (void)h;return -1;
#endif
}
int pcm4_arm_restore(struct pcm4_arm_hook *h)
{
#if (defined(__arm__) && defined(__QNXNTO__)) || defined(PCM4_ARM_HOOK_TEST)
    return write_entry(h,1);
#else
    (void)h;return -1;
#endif
}
void pcm4_arm_discard(struct pcm4_arm_hook *h)
{
#if (defined(__arm__) && defined(__QNXNTO__)) || defined(PCM4_ARM_HOOK_TEST)
    if(h && !h->installed && h->trampoline) {
        munmap(h->trampoline,16);memset(h,0,sizeof(*h));
    }
#else
    (void)h;
#endif
}
