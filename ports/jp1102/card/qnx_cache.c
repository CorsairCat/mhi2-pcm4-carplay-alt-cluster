/* ARM compiler runtime service for QNX 6.5, cache operations only. */
#include <stdint.h>
#include <sys/mman.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>

__attribute__((visibility("hidden")))
void __clear_cache(void *first,void *last)
{
    uintptr_t start=(uintptr_t)first;
    uintptr_t end=(uintptr_t)last;
    long page=sysconf(_SC_PAGESIZE);
    if (end<=start) return;
    if (page<=0) abort();
    start-=start%(uintptr_t)page;
    while(msync((void*)start,end-start,MS_CACHE_ONLY|MS_SYNC|MS_INVALIDATE_ICACHE)<0)
        if(errno!=EINTR) abort();
}
