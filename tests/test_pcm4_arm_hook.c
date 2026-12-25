/* Execute the actual patcher logic with injected OS operations. Never execute
 * copied ARM instructions or change host page permissions. */
#define _GNU_SOURCE
#include <assert.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <errno.h>
static long page_size=4096;
static unsigned protections,fail_protection,allocations,unmaps,fail_allocation;
static unsigned remaps,fail_remap,fail_shadow,wrong_address;
static unsigned fail_rx;
static int protection_error=EINVAL;
static jmp_buf fatal;
static long fake_sysconf(int name){assert(name==_SC_PAGESIZE);return page_size;}
static void *fake_mmap(void *at,size_t size,int protection,int flags,int fd,off_t offset)
{
    assert(protection==(PROT_READ|PROT_WRITE));
    if(flags&MAP_FIXED) {
        assert(at && size==(size_t)page_size && fd==-1 && offset==0);
        assert(flags==(MAP_PRIVATE|MAP_ANON|MAP_FIXED));remaps++;
        if(fail_remap){errno=ENOMEM;return MAP_FAILED;}
        if(wrong_address)return (char *)at+page_size;
        memset(at,0,size);return at;
    }
    assert(!at && size==16);
    assert(flags==(MAP_PRIVATE|MAP_ANON) && fd==-1 && offset==0);
    if(fail_allocation)return MAP_FAILED;
    allocations++;return calloc(1,size);
}
static int fake_mprotect(void *at,size_t size,int protection)
{
    assert(at && (size==16 || size==(size_t)page_size));
    assert(protection==(PROT_READ|PROT_WRITE) || protection==(PROT_READ|PROT_EXEC));
    protections++;if(protections==fail_protection || (remaps && fail_rx && protection==(PROT_READ|PROT_EXEC))){errno=protection_error;return -1;}return 0;
}
static void *last_shadow;
static void *fake_malloc(size_t size)
{if(fail_shadow){errno=ENOMEM;return NULL;}return last_shadow=malloc(size);}
static void fake_free(void *at){if(at==last_shadow)last_shadow=NULL;free(at);}
static int fake_munmap(void *at,size_t size)
{assert(at && size==16);free(at);unmaps++;return 0;}
/* The real _exit ends the process; the test jumps back, so free the shadow
 * page the wrong-address path still holds (LeakSanitizer on Linux). */
static void fake_exit(int code){assert(code==126);free(last_shadow);last_shadow=NULL;longjmp(fatal,1);}
#define PCM4_ARM_HOOK_TEST 1
#define sysconf fake_sysconf
#define mmap fake_mmap
#define mprotect fake_mprotect
#define munmap fake_munmap
#define _exit fake_exit
#define malloc fake_malloc
#define free fake_free
#include "../native/pcm4_arm_hook.c"
static const uint32_t first=0xe92d4ff0u,second=0xed2d8b02u;
static struct pcm4_arm_hook hook;
static uint32_t *entry;
static void reset(void)
{
    memset(&hook,0,sizeof(hook));entry[0]=first;entry[1]=second;
    page_size=4096;protections=fail_protection=fail_allocation=0;
    remaps=fail_remap=fail_shadow=wrong_address=fail_rx=0;protection_error=EINVAL;
}
static int prepare(void)
{return pcm4_arm_prepare(&hook,entry,(void *)(uintptr_t)0x2000,first,second);}
int main(void)
{
    void *memory;unsigned before;uint32_t *stub;
    assert(!posix_memalign(&memory,4096,8192));entry=memory;reset();
    assert(pcm4_arm_install(NULL)==-1 && pcm4_arm_restore(NULL)==-1);
    assert(pcm4_arm_install(&hook)==-1);
    assert(pcm4_arm_prepare(&hook,entry,NULL,first,second)==-1);
    assert(pcm4_arm_prepare(&hook,(char *)entry+1,(void *)(uintptr_t)0x2000,first,second)==-1);
    assert(pcm4_arm_prepare(&hook,entry,(void *)(uintptr_t)0x2001,first,second)==-1);
    entry[0]=0xe59f0000u; /* PC-relative literal load, unsafe to copy verbatim. */
    assert(pcm4_arm_prepare(&hook,entry,(void *)(uintptr_t)0x2000,entry[0],second)==-1);
    reset();entry[1]^=1;assert(prepare()==-1);assert(!allocations);
    reset();fail_allocation=1;assert(prepare()==-1 && !hook.entry);
    reset();fail_protection=1;before=unmaps;
    assert(prepare()==-1 && unmaps==before+1 && !hook.entry);
    reset();assert(!prepare());stub=hook.trampoline;
    assert(stub[0]==first && stub[1]==second && stub[2]==0xe51ff004u &&
           stub[3]==(uint32_t)(uintptr_t)entry+8);
    assert(prepare()==-1); /* Do not leak/replace a prepared trampoline. */
    page_size=0;assert(pcm4_arm_install(&hook)==-1);page_size=3000;
    assert(pcm4_arm_install(&hook)==-1);page_size=4096;
    entry[0]^=1;assert(pcm4_arm_install(&hook)==-1 && protections==1);
    entry[0]=first;fail_protection=2;
    assert(pcm4_arm_install(&hook)==-1 && !hook.installed && entry[0]==first);
    fail_protection=0;assert(!pcm4_arm_install(&hook) && hook.installed);
    assert(entry[0]==0xe51ff004u && entry[1]==0x2000);
    assert(pcm4_arm_install(&hook)==-1);
    before=unmaps;pcm4_arm_discard(&hook);assert(unmaps==before && hook.trampoline);
    entry[1]=0x3000;assert(pcm4_arm_restore(&hook)==-1 && hook.installed);
    entry[1]=0x2000;fail_protection=protections+1;
    assert(pcm4_arm_restore(&hook)==-1 && hook.installed);
    fail_protection=0;assert(!pcm4_arm_restore(&hook) && !hook.installed);
    assert(entry[0]==first && entry[1]==second);
    pcm4_arm_discard(&hook);assert(!hook.trampoline);
    reset();assert(!prepare());fail_protection=3;
    if(!setjmp(fatal)) {pcm4_arm_install(&hook);assert(!"RX failure must terminate rather than return success");}
    /* Process would have exited; the fake backend lets us inspect the failure. */
    assert(entry[0]==0xe51ff004u);pcm4_arm_discard(&hook);
    reset();assert(!prepare());pcm4_arm_discard(&hook);
    /* The actual target returned EACCES for file-backed text. Preserve every
     * neighboring byte and a second hook sharing the same page through both
     * installs and reverse-order rollback. */
    reset();memset((char *)entry+8,0xa5,4096-8);assert(!prepare());
    fail_protection=protections+1;protection_error=EACCES;
    assert(!pcm4_arm_install(&hook) && hook.installed && remaps==1);
    {struct pcm4_arm_hook other={0};uint32_t *next=entry+16;size_t j;
     next[0]=first;next[1]=second;
     assert(!pcm4_arm_prepare(&other,next,(void *)(uintptr_t)0x3000,first,second));
     fail_protection=protections+1;protection_error=EPERM;
     assert(!pcm4_arm_install(&other) && remaps==2);
     assert(entry[0]==0xe51ff004u && entry[1]==0x2000);
     for(j=8;j<4096;j++)if(j<64 || j>=72)assert(((unsigned char *)entry)[j]==0xa5);
     fail_protection=protections+1;assert(!pcm4_arm_restore(&other) && remaps==3);
     assert(entry[0]==0xe51ff004u && next[0]==first && next[1]==second);
     pcm4_arm_discard(&other);}
    fail_protection=protections+1;assert(!pcm4_arm_restore(&hook) && remaps==4);
    assert(entry[0]==first && entry[1]==second);pcm4_arm_discard(&hook);
    reset();assert(!prepare());fail_protection=2;protection_error=EACCES;fail_shadow=1;
    assert(pcm4_arm_install(&hook)==-1 && !remaps && entry[0]==first);pcm4_arm_discard(&hook);
    reset();assert(!prepare());fail_protection=2;protection_error=EACCES;fail_remap=1;
    assert(pcm4_arm_install(&hook)==-1 && errno==ENOMEM && !hook.installed && entry[0]==first);
    pcm4_arm_discard(&hook);
    reset();assert(!prepare());fail_protection=2;protection_error=EACCES;wrong_address=1;
    if(!setjmp(fatal)){pcm4_arm_install(&hook);assert(!"wrong fixed address must terminate");}
    pcm4_arm_discard(&hook);
    reset();assert(!prepare());fail_protection=2;protection_error=EACCES;
    fail_rx=1;
    if(!setjmp(fatal)){pcm4_arm_install(&hook);assert(!"private clone RX failure must terminate");}
    assert(remaps==1 && entry[0]==0xe51ff004u);
    pcm4_arm_discard(&hook);
    assert(allocations==unmaps);
    free(memory);
    puts("PASS: actual ARM patcher: guards, RW/RX failures, private-page fallback, whole-page preservation, shared-page hooks, reverse rollback, allocation/remap failures and cleanup (mock OS; no ARM execution)");
    return 0;
}
