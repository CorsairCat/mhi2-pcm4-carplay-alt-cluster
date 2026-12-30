/* Host test: the A17/A20r5 state-18 release is gated to the CN MU0815 SI. */
#include <assert.h>
#include <stdio.h>
#include "si_runtime_guard.c"
int main(void) {
    struct si_cave_header us, er, cn, other, mu0816, mu1101, mu0818, mu1302;
    memset(&mu0818, 0, sizeof mu0818);
    mu0818.controller_ptr = 0x1c6768u; mu0818.record_ctor = 0x169e40u; mu0818.connect_fn = 0x1669e8u; mu0818.publish = 0x1842e0u;
    memset(&mu0816, 0, sizeof mu0816); memset(&mu1101, 0, sizeof mu1101);
    mu0816.controller_ptr = 0x1c6778u; mu0816.record_ctor = 0x169e48u; mu0816.connect_fn = 0x1669f0u; mu0816.publish = 0x1842e8u;
    mu1101.controller_ptr = 0x1c7c40u; mu1101.record_ctor = 0x16ae98u; mu1101.connect_fn = 0x1679d4u; mu1101.publish = 0x1851f0u;
    memset(&mu1302, 0, sizeof mu1302);
    mu1302.controller_ptr = 0x1c7c48u; mu1302.record_ctor = 0x16aea0u; mu1302.connect_fn = 0x1679dcu; mu1302.publish = 0x1851f8u;
    memset(&er, 0, sizeof er);
    er.controller_ptr = 0x1c7c30u; er.record_ctor = 0x16ae90u; er.connect_fn = 0x1679ccu; er.publish = 0x1851e8u;
    memset(&us, 0, sizeof us); memset(&cn, 0, sizeof cn); memset(&other, 0, sizeof other);
    us.controller_ptr = 0x1c7c90u; us.record_ctor = 0x16ae90u; us.connect_fn = 0x1679ccu; us.publish = 0x1851e8u;
    cn.controller_ptr = 0x1c6770u; cn.record_ctor = 0x169e40u; cn.connect_fn = 0x1669e8u; cn.publish = 0x1842e0u;
    other.controller_ptr = 0x1c6770u; other.record_ctor = 0x169e40u; other.connect_fn = 0x1669e8u; other.publish = 0x1851e8u;
    g_cave_valid = 0; g_cave_hdr = cn;
    assert(!si_guard_is_pcm4() && !si_guard_is_pcm4_mu0815());
    g_cave_valid = 1; g_cave_hdr = cn;
    assert(si_guard_is_pcm4() && si_guard_is_pcm4_mu0815());
    g_cave_hdr = us;
    assert(si_guard_is_pcm4() && !si_guard_is_pcm4_mu0815());
    g_cave_hdr = er;
    assert(si_guard_is_pcm4() && !si_guard_is_pcm4_mu0815());
    g_cave_hdr = mu0816;
    assert(si_guard_is_pcm4() && si_guard_is_pcm4_mu0815());
    g_cave_hdr = mu0818;
    assert(si_guard_is_pcm4() && si_guard_is_pcm4_mu0815());
    g_cave_hdr = mu1101;
    assert(si_guard_is_pcm4() && !si_guard_is_pcm4_mu0815());
    g_cave_hdr = mu1302;
    assert(si_guard_is_pcm4() && !si_guard_is_pcm4_mu0815());
    g_cave_hdr = other;
    assert(!si_guard_is_pcm4() && !si_guard_is_pcm4_mu0815());
    puts("SI region gate PASS (state-18 release: MU0815, MU0816 and MU0818 on; MU1476, MU1394, MU1101 and MU1302 off; unknown not PCM4)");
    return 0;
}
