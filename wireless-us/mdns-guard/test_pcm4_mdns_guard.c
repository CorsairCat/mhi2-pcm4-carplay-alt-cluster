/* Host test for the parts of pcm4_mdns_guard.c that run without QNX procfs. */
#define GUARD_TEST 1
#pragma GCC diagnostic ignored "-Wunused-function"
#include "pcm4_mdns_guard.c"
#include <assert.h>
int main(void)
{
    assert(guard_marker_owner("1234\n") == 1234);
    assert(guard_marker_owner("1234\n5678\n") == 1234);
    assert(guard_marker_owner("1234") == 1234);
    assert(guard_marker_owner("1") == 0);
    assert(guard_marker_owner("0\n") == 0);
    assert(guard_marker_owner("-5\n") == 0);
    assert(guard_marker_owner("12x\n") == 0);
    assert(guard_marker_owner("") == 0);
    assert(guard_path_is_mdnsd("/mnt/app/armle/usr/sbin/mdnsd"));
    assert(guard_path_is_mdnsd("mnt/app/armle/usr/sbin/mdnsd"));
    assert(!guard_path_is_mdnsd("/mnt/app/armle/usr/sbin/mdnsd2"));
    assert(!guard_path_is_mdnsd("/usr/sbin/mdnsd"));
    assert(!managed_responder(1, SIGTERM, kill));
    assert(!managed_responder(4321, SIGHUP, kill));
    puts("mdns-guard host test: all ok");
    return 0;
}
