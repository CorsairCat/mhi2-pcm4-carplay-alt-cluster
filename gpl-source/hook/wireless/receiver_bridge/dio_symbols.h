/* Runtime firmware-agnostic symbol & guard resolver for MHI2Q dio_manager.
 *
 * Replaces hardcoded MU1316 (US P5087) addresses across capture_probe.c,
 * bridge.c, property_handoff.c, si_transport.c, si_location.c, and
 * now_playing.c. Resolves every required function, callsite, rodata literal,
 * and vtable slot dynamically from dio_manager's mapped ELF32 PT_LOAD segments
 * and dynamic symbols (.dynsym via dlsym), with strict uniqueness, branch-
 * target, thunk, and prologue verification. Fails closed (returns NULL) on any
 * mismatch.
 *
 * Zero ELF constructors (.init_array remains compiler-only); resolved lazily
 * once via pthread_once. Define CARPLAY_DIO_SYMBOLS_IMPL in exactly one
 * translation unit (capture_probe.c, or standalone unit test).
 */
#ifndef CARPLAY_DIO_SYMBOLS_H
#define CARPLAY_DIO_SYMBOLS_H

#include <stddef.h>
#include <stdint.h>

struct dio_symbols {
    int valid;
    int fail_stage;

    /* Group A: CDIOManager capture (capture_probe.c) */
    uint32_t dio_manager_vptr;
    uint32_t dio_manager_dtor;
    uint32_t init_fn;
    uint32_t manager_new_return;
    uint32_t manager_new_size;
    int cn_family;              /* MU0815 code family: MU0815, MU0816, MU0818 */
    uint32_t next_new_return;
    uint32_t next_new_size;

    /* Group B: managed mDNS kill guard (capture_probe.c) */
    uint32_t kill_stop_call;
    uint32_t kill_caller;

    /* Group C: interfaceName carplay0 -> uap0 (capture_probe.c) */
    uint32_t iface_set_site;
    uint32_t iface_caller;
    uint32_t iface_prop;

    /* Group D: bridge start/stop/display dims (bridge.c) */
    uint32_t display_dims_fn;
    uint32_t start_airplay_fn;
    uint32_t stop_airplay_fn;
    uint32_t airplay_thread_offset;
    uint32_t display_geometry_offset;

    /* Group E: copy-property handoff (property_handoff.c) */
    uint32_t delegate_slot3;
    uint32_t delegate_slot5;
    uint32_t delegate_slot6;
    uint32_t set_delegate_call;
    uint32_t set_delegate_caller;
    uint32_t prop_post_wait;
    uint32_t prop_wait_wrapper;
    uint32_t prop_wait_entry;
    uint32_t prop_worker_result;
    uint32_t prop_copy_helper;
    uint32_t prop_signal_entry;
    uint32_t prop_dtor_release;
    uint32_t prop_mutex_offset;
    uint32_t prop_ready_offset;
    uint32_t prop_value_offset;

    /* Group F: CSIService transport adapter (si_transport.c) */
    uint32_t si_svc_vtable;
    uint32_t si_svc_init_fn;
    uint32_t si_svc_setup_fn;
    uint32_t si_svc_notify_slot;
    uint32_t si_svc_notify_fn;
    uint32_t si_svc_notify_thunk;
    uint32_t si_svc_state_fn;
    uint32_t sharedptr_assign;

    /* Group G: CIAP2ServiceCinemo vehicle NMEA (si_location.c) */
    uint32_t si_loc_primary_slot;
    uint32_t si_loc_secondary_slot;
    uint32_t si_loc_primary_fn;
    uint32_t si_loc_secondary_fn;

    /* Group H: Now Playing listener & emitters (now_playing.c) */
    uint32_t np_track;
    uint32_t np_playback;
    uint32_t np_elapsed;
    uint32_t np_resolve_listener;
    uint32_t np_track_payload;
    uint32_t np_playback_payload;
    /* 0.7.15: telephony getters/queues on the same proxy (dio_telephony.c);
     * all 0 when not verified (telephony off, Now Playing unaffected). */
    uint32_t tel_phone_payload;
    uint32_t tel_phone;
    uint32_t tel_call_payload;
    uint32_t tel_call;
};

typedef uint32_t (*dio_sym_lookup_fn)(const char *name, void *ctx);

const struct dio_symbols *dio_symbols(void);
int dio_symbols_resolve_from(const uint8_t *rx_mem, uint32_t rx_va, uint32_t rx_size,
                                   const uint8_t *rw_mem, uint32_t rw_va, uint32_t rw_size,
                                   dio_sym_lookup_fn lookup, void *lookup_ctx,
                                   struct dio_symbols *out);

#ifdef CARPLAY_DIO_SYMBOLS_IMPL

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

struct dio_arm_word {
    uint32_t value;
    uint32_t mask;
};

/* Masked ARM32 signatures verified across US_P5087, ER_P5092, JP_P1017,
 * CN_K1004, and CN_P1404 dio_manager binaries. Branch imm24 (0xFF000000) and
 * PC-relative literal loads (0xFFFFF000) are masked; all opcodes, registers,
 * struct offsets, and immediates are exact. */
static const struct dio_arm_word DIO_SIG_INIT_FN[] = {
    {0xe92d45f0u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe59f5000u, 0xfffff000u}, {0xe24dd01cu, 0xffffffffu},
    {0xe1a06001u, 0xffffffffu}, {0xe1a08002u, 0xffffffffu}, {0xe08f5005u, 0xffffffffu}, {0xeb000000u, 0xff000000u},
    {0xe5846050u, 0xffffffffu}, {0xe59f3000u, 0xfffff000u}, {0xe3a00e2fu, 0xffffffffu}, {0xe7957003u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xeb000000u, 0xff000000u}, {0xe2841040u, 0xffffffffu}, {0xe1a06000u, 0xffffffffu},
    {0xeb000000u, 0xff000000u}, {0xe3560000u, 0xffffffffu}, {0xe5846038u, 0xffffffffu}, {0x0a000000u, 0xff000000u},
    {0xe3a00070u, 0xffffffffu}, {0xe1a01007u, 0xffffffffu}, {0xeb000000u, 0xff000000u}, {0xe1a06000u, 0xffffffffu},
    {0xeb000000u, 0xff000000u}, {0xe3560000u, 0xffffffffu}
};
/* US MU1476 controller initialization. Pin both allocation calls and
 * their constructor branches because the allocation size gates capture. */
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_INIT[] = {
    {0xe92d45f0u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe59f5360u, 0xffffffffu}, {0xe24dd01cu, 0xffffffffu},
    {0xe1a06001u, 0xffffffffu}, {0xe1a08002u, 0xffffffffu}, {0xe08f5005u, 0xffffffffu}, {0xebfef12cu, 0xffffffffu},
    {0xe584604cu, 0xffffffffu}, {0xe59f3348u, 0xffffffffu}, {0xe3a00d16u, 0xffffffffu}, {0xe7957003u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe8061u, 0xffffffffu}, {0xe1a01008u, 0xffffffffu}, {0xe1a06000u, 0xffffffffu},
    {0xebffa0c8u, 0xffffffffu}, {0xe3560000u, 0xffffffffu}, {0xe5846038u, 0xffffffffu}, {0x0a00007bu, 0xffffffffu},
    {0xe3a00070u, 0xffffffffu}, {0xe1a01007u, 0xffffffffu}, {0xebfe8058u, 0xffffffffu}, {0xe1a06000u, 0xffffffffu},
    {0xebffc85bu, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_KILL_STOP[] = {
    {0xe3580000u, 0xffffffffu}, {0xe1a00005u, 0xffffffffu}, {0x13a0100fu, 0xffffffffu}, {0x03a01009u, 0xffffffffu},
    {0xeb000000u, 0xff000000u}
};
static const struct dio_arm_word DIO_SIG_IFACE_SET[] = {
    {0xe794200au, 0xffffffffu}, {0xe084c00cu, 0xffffffffu}, {0xe98d1100u, 0xffffffffu}, {0xe3e0c000u, 0xffffffffu},
    {0xe58dc00cu, 0xffffffffu}, {0xeb000000u, 0xff000000u}, {0xe5951008u, 0xffffffffu}, {0xe5913200u, 0xffffffffu}
};
/* Porsche loads the same property as Audi and reads a different field
 * immediately after the call. Check the complete argument setup. */
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_IFACE[] = {
    {0xe59f677cu, 0xffffffffu}, {0xe59fa784u, 0xffffffffu}, {0xe084c006u, 0xffffffffu}, {0xe595000cu, 0xffffffffu},
    {0xe3a08000u, 0xffffffffu}, {0xe28ccfabu, 0xffffffffu}, {0xe58dc000u, 0xffffffffu}, {0xe1a01008u, 0xffffffffu},
    {0xe59fc76cu, 0xffffffffu}, {0xe3a03001u, 0xffffffffu}, {0xe794200au, 0xffffffffu}, {0xe084c00cu, 0xffffffffu},
    {0xe98d1100u, 0xffffffffu}, {0xe3e0c000u, 0xffffffffu}, {0xe58dc00cu, 0xffffffffu}, {0xebfed68fu, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_SET_DELEGATE[] = {
    {0xe1a01008u, 0xffffffffu}, {0xe595000cu, 0xffffffffu}, {0xe0848006u, 0xffffffffu}, {0xe58d2080u, 0xffffffffu},
    {0xe58d304cu, 0xffffffffu}, {0xeb000000u, 0xff000000u}, {0xe3a0c000u, 0xffffffffu}, {0xe595000cu, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_DISPLAY_DIMS[] = {
    {0xe3510000u, 0xffffffffu}, {0xe59f2000u, 0xfffff000u}, {0xe1a03000u, 0xffffffffu}, {0xe08f2002u, 0xffffffffu},
    {0x0a000000u, 0xff000000u}, {0xe3510001u, 0xffffffffu}, {0x0a000000u, 0xff000000u}, {0xe3510002u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0x15802000u, 0xffffffffu}, {0x15802004u, 0xffffffffu}, {0x0a000000u, 0xff000000u}
};
static const struct dio_arm_word DIO_SIG_START_AIRPLAY[] = {
    {0xe92d40f0u, 0xffffffffu}, {0xe59f4000u, 0xfffff000u}, {0xe59f3000u, 0xfffff000u}, {0xe1a07000u, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu}, {0xe24dd034u, 0xffffffffu}, {0xe1a06001u, 0xffffffffu}, {0xe7940003u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_STOP_AIRPLAY[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe59f4000u, 0xfffff000u}, {0xe59f6000u, 0xfffff000u}, {0xe1a05000u, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu}, {0xe24dd008u, 0xffffffffu}, {0xe7940006u, 0xffffffffu}, {0xe1d033f8u, 0xffffffffu},
    {0xe3530002u, 0xffffffffu}, {0xda000000u, 0xff000000u}, {0xe5950168u, 0xffffffffu}, {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xff000000u}, {0xeb000000u, 0xff000000u}, {0xe5953168u, 0xffffffffu}, {0xe1a00003u, 0xffffffffu}
};
/* US MU1476 CDIOManager::signalStopAirPlayMainThread. */
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_STOP[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe59f409cu, 0xffffffffu}, {0xe59f609cu, 0xffffffffu}, {0xe1a05000u, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu}, {0xe24dd008u, 0xffffffffu}, {0xe7940006u, 0xffffffffu}, {0xe1d033f8u, 0xffffffffu},
    {0xe3530002u, 0xffffffffu}, {0xda00000au, 0xffffffffu}, {0xe59501b0u, 0xffffffffu}, {0xe3500000u, 0xffffffffu},
    {0x0a00000eu, 0xffffffffu}, {0xebfffdc0u, 0xffffffffu}, {0xe59531b0u, 0xffffffffu}, {0xe1a00003u, 0xffffffffu},
    {0xe5933000u, 0xffffffffu}, {0xe5933010u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu}, {0xe28dd008u, 0xffffffffu},
    {0xe8bd8070u, 0xffffffffu}
};
/* Stock HMI stores width and height twice in the manager. */
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_GEOMETRY[] = {
    {0xe59430e8u, 0xffffffffu}, {0xe1a0100cu, 0xffffffffu}, {0xe5968004u, 0xffffffffu}, {0xe1a0200eu, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu}, {0xe583c268u, 0xffffffffu}, {0xe583e26cu, 0xffffffffu}, {0xe583c270u, 0xffffffffu},
    {0xe583e274u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PROP_POST_WAIT[] = {
    {0xeb000000u, 0xff000000u}, {0xe1a00004u, 0xffffffffu}, {0xe3e01000u, 0xffffffffu}, {0xeb000000u, 0xff000000u}
};
static const struct dio_arm_word DIO_SIG_PROP_WAIT_WRAP[] = {
    {0xe2800e19u, 0xffffffffu}, {0xe3a02000u, 0xffffffffu}, {0xea000000u, 0xff000000u}
};
static const struct dio_arm_word DIO_SIG_PROP_WAIT_ENT[] = {
    {0xe92d4ff0u, 0xffffffffu}, {0xe1a07001u, 0xffffffffu}, {0xe59f1000u, 0xfffff000u}, {0xe24dd044u, 0xffffffffu},
    {0xe2806010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe1a00006u, 0xffffffffu}, {0xe58d2020u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PROP_WORKER[] = {
    {0xe58411f0u, 0xffffffffu}, {0x058431f4u, 0xffffffffu}, {0x0a000000u, 0xff000000u}, {0xe1a02005u, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu}, {0xe1a03001u, 0xffffffffu}, {0xe284cf7du, 0xffffffffu}, {0xe58dc000u, 0xffffffffu},
    {0xeb000000u, 0xff000000u}, {0xe58401f0u, 0xffffffffu}, {0xe2840e19u, 0xffffffffu}, {0xe28dd00cu, 0xffffffffu},
    {0xe8bd4030u, 0xffffffffu}, {0xea000000u, 0xff000000u}
};
static const struct dio_arm_word DIO_SIG_PROP_SIGNAL[] = {
    {0xe92d40f0u, 0xffffffffu}, {0xe2806010u, 0xffffffffu}, {0xe24dd00cu, 0xffffffffu}, {0xe1a05000u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe59f4000u, 0xfffff000u}, {0xeb000000u, 0xff000000u}, {0xe08f4004u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PROP_DTOR_REL[] = {
    {0xe59401f0u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xff000000u}, {0xeb000000u, 0xff000000u},
    {0xe59402e0u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_WAIT_WRAP[] = {
    {0xe2800f76u, 0xffffffffu}, {0xe3a02000u, 0xffffffffu}, {0xea007c89u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_PROP_WORKER_A[] = {
    {0xe3550000u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0x030e35cfu, 0xffffffffu}, {0xe5841238u, 0xffffffffu},
    {0x034f3fffu, 0xffffffffu}, {0xe5841234u, 0xffffffffu}, {0x05843238u, 0xffffffffu}, {0x0a000006u, 0xffffffffu},
    {0xe1a02005u, 0xffffffffu}, {0xe1a00004u, 0xffffffffu}, {0xe1a03001u, 0xffffffffu}, {0xe284cf8eu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu}, {0xebffffa5u, 0xffffffffu}, {0xe5840234u, 0xffffffffu}, {0xe2840f76u, 0xffffffffu},
    {0xe28dd00cu, 0xffffffffu}, {0xe8bd4030u, 0xffffffffu}, {0xea007b1du, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_PROP_WORKER_B[] = {
    {0xe3550000u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0x030e35cfu, 0xffffffffu}, {0xe5841238u, 0xffffffffu},
    {0x034f3fffu, 0xffffffffu}, {0xe5841234u, 0xffffffffu}, {0x05843238u, 0xffffffffu}, {0x0a000006u, 0xffffffffu},
    {0xe1a02005u, 0xffffffffu}, {0xe1a00004u, 0xffffffffu}, {0xe1a03001u, 0xffffffffu}, {0xe284cf8eu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu}, {0xebfffce3u, 0xffffffffu}, {0xe5840234u, 0xffffffffu}, {0xe2840f76u, 0xffffffffu},
    {0xe28dd00cu, 0xffffffffu}, {0xe8bd4030u, 0xffffffffu}, {0xea005730u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_PROP_DTOR_REL[] = {
    {0xe5940234u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebfed895u, 0xffffffffu},
    {0xe5940314u, 0xffffffffu}, {0xe3a03000u, 0xffffffffu}, {0xe5843234u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_SI_SVC_STATE[] = {
    {0xe92d40f0u, 0xffffffffu}, {0xe59f4000u, 0xfffff000u}, {0xe59f5000u, 0xfffff000u}, {0xe24dd00cu, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu}, {0xe1a07000u, 0xffffffffu}, {0xe1a06001u, 0xffffffffu}, {0xe7943005u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_SI_SVC_INIT[] = {
    {0xe5913000u, 0xffffffffu}, {0xe92d41f0u, 0xffffffffu}, {0xe3530000u, 0xffffffffu}, {0xe59f4000u, 0xfffff000u}
};
static const struct dio_arm_word DIO_SIG_SI_SVC_SETUP[] = {
    {0xe92d4ff0u, 0xffffffffu}, {0xe59f4000u, 0xfffff000u}, {0xe59f6000u, 0xfffff000u}, {0xe1a05000u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_SI_SVC_SETUP[] = {
    {0xe92d4ff0u, 0xffffffffu}, {0xe59f42a8u, 0xffffffffu}, {0xe59f52a8u, 0xffffffffu}, {0xe1a06000u, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu}, {0xe24dd0acu, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xe1d033f8u, 0xffffffffu},
    {0xe3530002u, 0xffffffffu}, {0xda000014u, 0xffffffffu}, {0xe3a0000fu, 0xffffffffu}, {0xebff1eb2u, 0xffffffffu}
};
/* CIAP2ServiceJob_SendGPSData dispatch and the CIpodAP2Service receiver.
 * The latter consumes a shared vector with 12-byte string entries. */
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_LOC_DISPATCH[] = {
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe5900008u, 0xffffffffu},
    {0xeb0001a2u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu},
    {0xe5903004u, 0xffffffffu}, {0xe284101cu, 0xffffffffu}, {0xe2800004u, 0xffffffffu},
    {0xe5933010u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu}, {0xe3a00000u, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_LOC_VECTOR[] = {
    {0xe59a3000u, 0xffffffffu}, {0xe1530005u, 0xffffffffu}, {0x0a000037u, 0xffffffffu},
    {0xe59a3004u, 0xffffffffu}, {0xe1530005u, 0xffffffffu}, {0x0a000034u, 0xffffffffu},
    {0xe59f23e0u, 0xffffffffu}, {0xe7942002u, 0xffffffffu}, {0xe1520005u, 0xffffffffu},
    {0x0a000030u, 0xffffffffu}, {0xe5932000u, 0xffffffffu}, {0xe1520005u, 0xffffffffu},
    {0x0a00002du, 0xffffffffu}, {0xe59fc3c8u, 0xffffffffu}, {0xe28d2018u, 0xffffffffu},
    {0xe58db014u, 0xffffffffu}, {0xe1a06005u, 0xffffffffu}, {0xe28d7028u, 0xffffffffu},
    {0xe28d9e13u, 0xffffffffu}, {0xe1a0b002u, 0xffffffffu}, {0xe58dc010u, 0xffffffffu},
    {0xe5932004u, 0xffffffffu}, {0xe1a00007u, 0xffffffffu}, {0xe2866001u, 0xffffffffu},
    {0xe0821005u, 0xffffffffu}, {0xe7922005u, 0xffffffffu}, {0xe285500cu, 0xffffffffu},
    {0xe3520000u, 0xffffffffu}, {0x0a000012u, 0xffffffffu}, {0xe5912004u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1476_LOC_VECTOR_TAIL[] = {
    {0xe59a3004u, 0xffffffffu}, {0xe5932000u, 0xffffffffu}, {0xe1560002u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_SI_LOC_FN[] = {
    {0xe5d030c4u, 0xffffffffu}, {0xe92d47f0u, 0xffffffffu}, {0xe3530000u, 0xffffffffu}, {0xe59f4000u, 0xfffff000u}
};
static const struct dio_arm_word DIO_SIG_PCM4_NP_TRACK_PAYLOAD[] = {
    {0xe92d4010u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0xe5900018u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000004u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xeb000503u, 0xffffffffu},
    {0xe5940018u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu},
    {0xebfffe4eu, 0xffffffffu},
    {0xe5840018u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_TRACK_QUEUE[] = {
    {0xe5903018u, 0xffffffffu},
    {0xe92d4010u, 0xffffffffu},
    {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0x15802018u, 0xffffffffu},
    {0x0a000007u, 0xffffffffu},
    {0xe5942008u, 0xffffffffu},
    {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu},
    {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu},
    {0xe8bd4010u, 0xffffffffu},
    {0xea003be6u, 0xffffffffu},
    {0xebfffe5bu, 0xffffffffu},
    {0xe1a03000u, 0xffffffffu},
    {0xeafffff4u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_PLAYBACK_PAYLOAD[] = {
    {0xe92d4010u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0xe590001cu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000004u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xeb000504u, 0xffffffffu},
    {0xe594001cu, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu},
    {0xebfffe52u, 0xffffffffu},
    {0xe584001cu, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_PLAYBACK_QUEUE[] = {
    {0xe590301cu, 0xffffffffu},
    {0xe92d4010u, 0xffffffffu},
    {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0x1580201cu, 0xffffffffu},
    {0x0a000007u, 0xffffffffu},
    {0xe5942008u, 0xffffffffu},
    {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu},
    {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu},
    {0xe8bd4010u, 0xffffffffu},
    {0xea003c06u, 0xffffffffu},
    {0xebfffe5fu, 0xffffffffu},
    {0xe1a03000u, 0xffffffffu},
    {0xeafffff4u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_ELAPSED[] = {
    {0xe92d4070u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0xe1a05001u, 0xffffffffu},
    {0xebfffe5bu, 0xffffffffu},
    {0xe5942008u, 0xffffffffu},
    {0xedd40b04u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu},
    {0xe580501cu, 0xffffffffu},
    {0xedc00b04u, 0xffffffffu},
    {0xe5802008u, 0xffffffffu},
    {0xe8bd4070u, 0xffffffffu},
    {0xea003c15u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_TRACK_LAYOUT[] = {
    {0xe3a03000u, 0xffffffffu},
    {0xe1a00008u, 0xffffffffu},
    {0xe5843028u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu},
    {0xe2846054u, 0xffffffffu},
    {0xebffadbcu, 0xffffffffu},
    {0xe1a0000au, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu},
    {0xe1a0500du, 0xffffffffu},
    {0xebffae1bu, 0xffffffffu},
    {0xe1a02008u, 0xffffffffu},
    {0xe1a0300au, 0xffffffffu},
    {0xe28d8050u, 0xffffffffu},
    {0xe1a0000du, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu},
    {0xebffad5bu, 0xffffffffu},
    {0xe28da060u, 0xffffffffu},
    {0xe1a00008u, 0xffffffffu},
    {0xe1a01006u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_PLAYBACK_LAYOUT[] = {
    {0xe280500cu, 0xffffffffu},
    {0xe28d6010u, 0xffffffffu},
    {0xe3a02000u, 0xffffffffu},
    {0xe1a01005u, 0xffffffffu},
    {0xe5802008u, 0xffffffffu},
    {0xe5832000u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu},
    {0xe5832004u, 0xffffffffu},
    {0xe28d4020u, 0xffffffffu},
    {0xebffade7u, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_LISTENER_DROP[] = {
    {0xe5902008u, 0xffffffffu},
    {0xe590300cu, 0xffffffffu},
    {0xe92d41f0u, 0xffffffffu},
    {0xe1923003u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_LISTENER_OWNER[] = {
    {0xe2840008u, 0xffffffffu},
    {0xebff262fu, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_LISTENER_RESOLVE[] = {
    {0xe92d4070u, 0xffffffffu},
    {0xed2d8b02u, 0xffffffffu},
    {0xe59f4050u, 0xffffffffu},
    {0xec410b18u, 0xffffffffu},
    {0xe59f504cu, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu},
    {0xebffb1cdu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu},
    {0xebffb42eu, 0xffffffffu},
    {0xe59f3034u, 0xffffffffu},
    {0xec510b18u, 0xffffffffu},
    {0xe7942003u, 0xffffffffu},
    {0xeb00323cu, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu},
    {0xebffb38bu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu},
    {0xebffb1d8u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu},
    {0xecbd8b02u, 0xffffffffu},
    {0xe8bd8070u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_LISTENER_EXACT[] = {
    {0xeb0002e8u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0afffff9u, 0xffffffffu},
    {0xe590301cu, 0xffffffffu},
    {0xe285101cu, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xe5933018u, 0xffffffffu},
    {0xe12fff33u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_TARGET_0[] = {
    {0xe92d47f0u, 0xffffffffu},
    {0xe59f40c8u, 0xffffffffu},
    {0xe59f50c8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu},
    {0xe1a07001u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu},
    {0xebffb174u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_TARGET_1[] = {
    {0xe30f9fffu, 0xffffffffu},
    {0xe0077009u, 0xffffffffu},
    {0xe59c2000u, 0xffffffffu},
    {0xe5923000u, 0xffffffffu},
    {0xe1530006u, 0xffffffffu},
    {0x0a000014u, 0xffffffffu},
    {0xe3a03000u, 0xffffffffu},
    {0xe2833001u, 0xffffffffu},
    {0xe1530000u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_PCM4_NP_TARGET_2[] = {
    {0xe5926008u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu},
    {0xebffb31bu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu},
    {0xebffb168u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu},
    {0xe8bd87f0u, 0xffffffffu},
    {0xe5923004u, 0xffffffffu},
};

/* ER K5126_1 / MU1394 (5.51.6 SR1) dio_manager 16ce48ea: the US MU1476
 * code relinked. Every array below is the US array at its ER address;
 * words differ from US only in branch displacements and literal offsets
 * (checked by the generator). The manager code sits at US + 0x18; the
 * now-playing copies were chosen by call evidence (EXACT calls TARGET_0;
 * the queue cluster calls the two layout functions). */
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_INIT[] = {
    {0xe92d45f0u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0xe59f5360u, 0xffffffffu},
    {0xe24dd01cu, 0xffffffffu},
    {0xe1a06001u, 0xffffffffu},
    {0xe1a08002u, 0xffffffffu},
    {0xe08f5005u, 0xffffffffu},
    {0xebfef12cu, 0xffffffffu},
    {0xe584604cu, 0xffffffffu},
    {0xe59f3348u, 0xffffffffu},
    {0xe3a00d16u, 0xffffffffu},
    {0xe7957003u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu},
    {0xebfe8060u, 0xffffffffu},
    {0xe1a01008u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu},
    {0xebffa0c8u, 0xffffffffu},
    {0xe3560000u, 0xffffffffu},
    {0xe5846038u, 0xffffffffu},
    {0x0a00007bu, 0xffffffffu},
    {0xe3a00070u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu},
    {0xebfe8057u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu},
    {0xebffc85bu, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_IFACE[] = {
    {0xe59f677cu, 0xffffffffu},
    {0xe59fa784u, 0xffffffffu},
    {0xe084c006u, 0xffffffffu},
    {0xe595000cu, 0xffffffffu},
    {0xe3a08000u, 0xffffffffu},
    {0xe28ccfabu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu},
    {0xe1a01008u, 0xffffffffu},
    {0xe59fc76cu, 0xffffffffu},
    {0xe3a03001u, 0xffffffffu},
    {0xe794200au, 0xffffffffu},
    {0xe084c00cu, 0xffffffffu},
    {0xe98d1100u, 0xffffffffu},
    {0xe3e0c000u, 0xffffffffu},
    {0xe58dc00cu, 0xffffffffu},
    {0xebfed68eu, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_STOP[] = {
    {0xe92d4070u, 0xffffffffu},
    {0xe59f409cu, 0xffffffffu},
    {0xe59f609cu, 0xffffffffu},
    {0xe1a05000u, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu},
    {0xe24dd008u, 0xffffffffu},
    {0xe7940006u, 0xffffffffu},
    {0xe1d033f8u, 0xffffffffu},
    {0xe3530002u, 0xffffffffu},
    {0xda00000au, 0xffffffffu},
    {0xe59501b0u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a00000eu, 0xffffffffu},
    {0xebfffdc0u, 0xffffffffu},
    {0xe59531b0u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu},
    {0xe5933000u, 0xffffffffu},
    {0xe5933010u, 0xffffffffu},
    {0xe12fff33u, 0xffffffffu},
    {0xe28dd008u, 0xffffffffu},
    {0xe8bd8070u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_GEOMETRY[] = {
    {0xe59430e8u, 0xffffffffu},
    {0xe1a0100cu, 0xffffffffu},
    {0xe5968004u, 0xffffffffu},
    {0xe1a0200eu, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu},
    {0xe583c268u, 0xffffffffu},
    {0xe583e26cu, 0xffffffffu},
    {0xe583c270u, 0xffffffffu},
    {0xe583e274u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_WAIT_WRAP[] = {
    {0xe2800f76u, 0xffffffffu},
    {0xe3a02000u, 0xffffffffu},
    {0xea007c89u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_PROP_WORKER_A[] = {
    {0xe3550000u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu},
    {0x030e35cfu, 0xffffffffu},
    {0xe5841238u, 0xffffffffu},
    {0x034f3fffu, 0xffffffffu},
    {0xe5841234u, 0xffffffffu},
    {0x05843238u, 0xffffffffu},
    {0x0a000006u, 0xffffffffu},
    {0xe1a02005u, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu},
    {0xe1a03001u, 0xffffffffu},
    {0xe284cf8eu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu},
    {0xebffffa5u, 0xffffffffu},
    {0xe5840234u, 0xffffffffu},
    {0xe2840f76u, 0xffffffffu},
    {0xe28dd00cu, 0xffffffffu},
    {0xe8bd4030u, 0xffffffffu},
    {0xea007b1du, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_PROP_WORKER_B[] = {
    {0xe3550000u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu},
    {0x030e35cfu, 0xffffffffu},
    {0xe5841238u, 0xffffffffu},
    {0x034f3fffu, 0xffffffffu},
    {0xe5841234u, 0xffffffffu},
    {0x05843238u, 0xffffffffu},
    {0x0a000006u, 0xffffffffu},
    {0xe1a02005u, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu},
    {0xe1a03001u, 0xffffffffu},
    {0xe284cf8eu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu},
    {0xebfffce3u, 0xffffffffu},
    {0xe5840234u, 0xffffffffu},
    {0xe2840f76u, 0xffffffffu},
    {0xe28dd00cu, 0xffffffffu},
    {0xe8bd4030u, 0xffffffffu},
    {0xea005730u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_PROP_DTOR_REL[] = {
    {0xe5940234u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu},
    {0xebfed894u, 0xffffffffu},
    {0xe5940314u, 0xffffffffu},
    {0xe3a03000u, 0xffffffffu},
    {0xe5843234u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_SI_SVC_SETUP[] = {
    {0xe92d4ff0u, 0xffffffffu},
    {0xe59f42a8u, 0xffffffffu},
    {0xe59f52a8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu},
    {0xe24dd0acu, 0xffffffffu},
    {0xe7940005u, 0xffffffffu},
    {0xe1d033f8u, 0xffffffffu},
    {0xe3530002u, 0xffffffffu},
    {0xda000014u, 0xffffffffu},
    {0xe3a0000fu, 0xffffffffu},
    {0xebff1eb2u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_LOC_DISPATCH[] = {
    {0xe92d4010u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0xe5900008u, 0xffffffffu},
    {0xebffff50u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000004u, 0xffffffffu},
    {0xe5903004u, 0xffffffffu},
    {0xe284101cu, 0xffffffffu},
    {0xe2800004u, 0xffffffffu},
    {0xe5933010u, 0xffffffffu},
    {0xe12fff33u, 0xffffffffu},
    {0xe3a00000u, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_LOC_VECTOR[] = {
    {0xe59a3000u, 0xffffffffu},
    {0xe1530005u, 0xffffffffu},
    {0x0a000037u, 0xffffffffu},
    {0xe59a3004u, 0xffffffffu},
    {0xe1530005u, 0xffffffffu},
    {0x0a000034u, 0xffffffffu},
    {0xe59f23e0u, 0xffffffffu},
    {0xe7942002u, 0xffffffffu},
    {0xe1520005u, 0xffffffffu},
    {0x0a000030u, 0xffffffffu},
    {0xe5932000u, 0xffffffffu},
    {0xe1520005u, 0xffffffffu},
    {0x0a00002du, 0xffffffffu},
    {0xe59fc3c8u, 0xffffffffu},
    {0xe28d2018u, 0xffffffffu},
    {0xe58db014u, 0xffffffffu},
    {0xe1a06005u, 0xffffffffu},
    {0xe28d7028u, 0xffffffffu},
    {0xe28d9e13u, 0xffffffffu},
    {0xe1a0b002u, 0xffffffffu},
    {0xe58dc010u, 0xffffffffu},
    {0xe5932004u, 0xffffffffu},
    {0xe1a00007u, 0xffffffffu},
    {0xe2866001u, 0xffffffffu},
    {0xe0821005u, 0xffffffffu},
    {0xe7922005u, 0xffffffffu},
    {0xe285500cu, 0xffffffffu},
    {0xe3520000u, 0xffffffffu},
    {0x0a000012u, 0xffffffffu},
    {0xe5912004u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_LOC_VECTOR_TAIL[] = {
    {0xe59a3004u, 0xffffffffu},
    {0xe5932000u, 0xffffffffu},
    {0xe1560002u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_TRACK_PAYLOAD[] = {
    {0xe92d4010u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0xe5900018u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000004u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xeb0007efu, 0xffffffffu},
    {0xe5940018u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu},
    {0xeb00045du, 0xffffffffu},
    {0xe5840018u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_TRACK_QUEUE[] = {
    {0xe5903018u, 0xffffffffu},
    {0xe92d4010u, 0xffffffffu},
    {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0x15802018u, 0xffffffffu},
    {0x0a000007u, 0xffffffffu},
    {0xe5942008u, 0xffffffffu},
    {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu},
    {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu},
    {0xe8bd4010u, 0xffffffffu},
    {0xea0030cdu, 0xffffffffu},
    {0xeb00046au, 0xffffffffu},
    {0xe1a03000u, 0xffffffffu},
    {0xeafffff4u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_PLAYBACK_PAYLOAD[] = {
    {0xe92d4010u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0xe590001cu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000004u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xeb0007f0u, 0xffffffffu},
    {0xe594001cu, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu},
    {0xeb000461u, 0xffffffffu},
    {0xe584001cu, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_PLAYBACK_QUEUE[] = {
    {0xe590301cu, 0xffffffffu},
    {0xe92d4010u, 0xffffffffu},
    {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0x1580201cu, 0xffffffffu},
    {0x0a000007u, 0xffffffffu},
    {0xe5942008u, 0xffffffffu},
    {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu},
    {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu},
    {0xe8bd4010u, 0xffffffffu},
    {0xea0030edu, 0xffffffffu},
    {0xeb00046eu, 0xffffffffu},
    {0xe1a03000u, 0xffffffffu},
    {0xeafffff4u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_ELAPSED[] = {
    {0xe92d4070u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu},
    {0xe1a05001u, 0xffffffffu},
    {0xeb00046au, 0xffffffffu},
    {0xe5942008u, 0xffffffffu},
    {0xedd40b04u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu},
    {0xe580501cu, 0xffffffffu},
    {0xedc00b04u, 0xffffffffu},
    {0xe5802008u, 0xffffffffu},
    {0xe8bd4070u, 0xffffffffu},
    {0xea0030fcu, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_TRACK_LAYOUT[] = {
    {0xe3a03000u, 0xffffffffu},
    {0xe1a00008u, 0xffffffffu},
    {0xe5843028u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu},
    {0xe2846054u, 0xffffffffu},
    {0xebff9fb6u, 0xffffffffu},
    {0xe1a0000au, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu},
    {0xe1a0500du, 0xffffffffu},
    {0xebffa015u, 0xffffffffu},
    {0xe1a02008u, 0xffffffffu},
    {0xe1a0300au, 0xffffffffu},
    {0xe28d8050u, 0xffffffffu},
    {0xe1a0000du, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu},
    {0xebff9f55u, 0xffffffffu},
    {0xe28da060u, 0xffffffffu},
    {0xe1a00008u, 0xffffffffu},
    {0xe1a01006u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_PLAYBACK_LAYOUT[] = {
    {0xe280500cu, 0xffffffffu},
    {0xe28d6010u, 0xffffffffu},
    {0xe3a02000u, 0xffffffffu},
    {0xe1a01005u, 0xffffffffu},
    {0xe5802008u, 0xffffffffu},
    {0xe5832000u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu},
    {0xe5832004u, 0xffffffffu},
    {0xe28d4020u, 0xffffffffu},
    {0xebff9fe1u, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_LISTENER_DROP[] = {
    {0xe5902008u, 0xffffffffu},
    {0xe590300cu, 0xffffffffu},
    {0xe92d41f0u, 0xffffffffu},
    {0xe1923003u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_LISTENER_OWNER[] = {
    {0xe2840008u, 0xffffffffu},
    {0xebff3147u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_LISTENER_RESOLVE[] = {
    {0xe92d4070u, 0xffffffffu},
    {0xed2d8b02u, 0xffffffffu},
    {0xe59f4050u, 0xffffffffu},
    {0xec410b18u, 0xffffffffu},
    {0xe59f504cu, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu},
    {0xebffa6b4u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu},
    {0xebffa915u, 0xffffffffu},
    {0xe59f3034u, 0xffffffffu},
    {0xec510b18u, 0xffffffffu},
    {0xe7942003u, 0xffffffffu},
    {0xeb002724u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu},
    {0xebffa872u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu},
    {0xebffa6bfu, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu},
    {0xecbd8b02u, 0xffffffffu},
    {0xe8bd8070u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_LISTENER_EXACT[] = {
    {0xebfffcd8u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0afffff9u, 0xffffffffu},
    {0xe590301cu, 0xffffffffu},
    {0xe285101cu, 0xffffffffu},
    {0xe280001cu, 0xffffffffu},
    {0xe5933018u, 0xffffffffu},
    {0xe12fff33u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_TARGET_0[] = {
    {0xe92d47f0u, 0xffffffffu},
    {0xe59f40c8u, 0xffffffffu},
    {0xe59f50c8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu},
    {0xe1a07001u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu},
    {0xebffa65bu, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_TARGET_1[] = {
    {0xe30f9fffu, 0xffffffffu},
    {0xe0077009u, 0xffffffffu},
    {0xe59c2000u, 0xffffffffu},
    {0xe5923000u, 0xffffffffu},
    {0xe1530006u, 0xffffffffu},
    {0x0a000014u, 0xffffffffu},
    {0xe3a03000u, 0xffffffffu},
    {0xe2833001u, 0xffffffffu},
    {0xe1530000u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1394_NP_TARGET_2[] = {
    {0xe5926008u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu},
    {0xebffa802u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu},
    {0xebffa64fu, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu},
    {0xe8bd87f0u, 0xffffffffu},
    {0xe5923004u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_INIT[] = {
    {0xe92d45f0u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe59f53a8u, 0xffffffffu},
    {0xe24dd01cu, 0xffffffffu}, {0xe1a06001u, 0xffffffffu}, {0xe1a08002u, 0xffffffffu},
    {0xe08f5005u, 0xffffffffu}, {0xebfef90fu, 0xffffffffu}, {0xe5846050u, 0xffffffffu},
    {0xe59f3390u, 0xffffffffu}, {0xe3a00e31u, 0xffffffffu}, {0xe7957003u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe7eb6u, 0xffffffffu}, {0xe2841040u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xebffa33bu, 0xffffffffu}, {0xe3560000u, 0xffffffffu},
    {0xe5846038u, 0xffffffffu}, {0x0a000085u, 0xffffffffu}, {0xe3a00070u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe7eadu, 0xffffffffu}, {0xe1a06000u, 0xffffffffu},
    {0xebffc893u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_IFACE[] = {
    {0xe59f677cu, 0xffffffffu}, {0xe59fa784u, 0xffffffffu}, {0xe084c006u, 0xffffffffu},
    {0xe595000cu, 0xffffffffu}, {0xe3a08000u, 0xffffffffu}, {0xe28ccfabu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu}, {0xe1a01008u, 0xffffffffu}, {0xe59fc76cu, 0xffffffffu},
    {0xe3a03001u, 0xffffffffu}, {0xe794200au, 0xffffffffu}, {0xe084c00cu, 0xffffffffu},
    {0xe98d1100u, 0xffffffffu}, {0xe3e0c000u, 0xffffffffu}, {0xe58dc00cu, 0xffffffffu},
    {0xebfed191u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_STOP[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe59f409cu, 0xffffffffu}, {0xe59f609cu, 0xffffffffu},
    {0xe1a05000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe24dd008u, 0xffffffffu},
    {0xe7940006u, 0xffffffffu}, {0xe1d033f8u, 0xffffffffu}, {0xe3530002u, 0xffffffffu},
    {0xda00000au, 0xffffffffu}, {0xe59501b0u, 0xffffffffu}, {0xe3500000u, 0xffffffffu},
    {0x0a00000eu, 0xffffffffu}, {0xebfffdbfu, 0xffffffffu}, {0xe59531b0u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe5933000u, 0xffffffffu}, {0xe5933010u, 0xffffffffu},
    {0xe12fff33u, 0xffffffffu}, {0xe28dd008u, 0xffffffffu}, {0xe8bd8070u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_GEOMETRY[] = {
    {0xe59430e8u, 0xffffffffu}, {0xe1a0100cu, 0xffffffffu}, {0xe5968004u, 0xffffffffu},
    {0xe1a0200eu, 0xffffffffu}, {0xe1a00004u, 0xffffffffu}, {0xe583c268u, 0xffffffffu},
    {0xe583e26cu, 0xffffffffu}, {0xe583c270u, 0xffffffffu}, {0xe583e274u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_WAIT_WRAP[] = {
    {0xe2800f76u, 0xffffffffu}, {0xe3a02000u, 0xffffffffu}, {0xea0077e7u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_PROP_WORKER_A[] = {
    {0xe3550000u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0x030e35cfu, 0xffffffffu},
    {0xe5841238u, 0xffffffffu}, {0x034f3fffu, 0xffffffffu}, {0xe5841234u, 0xffffffffu},
    {0x05843238u, 0xffffffffu}, {0x0a000006u, 0xffffffffu}, {0xe1a02005u, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu}, {0xe1a03001u, 0xffffffffu}, {0xe284cf8eu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu}, {0xebffffa5u, 0xffffffffu}, {0xe5840234u, 0xffffffffu},
    {0xe2840f76u, 0xffffffffu}, {0xe28dd00cu, 0xffffffffu}, {0xe8bd4030u, 0xffffffffu},
    {0xea00767bu, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_PROP_WORKER_B[] = {
    {0xe3550000u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0x030e35cfu, 0xffffffffu},
    {0xe5841238u, 0xffffffffu}, {0x034f3fffu, 0xffffffffu}, {0xe5841234u, 0xffffffffu},
    {0x05843238u, 0xffffffffu}, {0x0a000006u, 0xffffffffu}, {0xe1a02005u, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu}, {0xe1a03001u, 0xffffffffu}, {0xe284cf8eu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu}, {0xebfffcf4u, 0xffffffffu}, {0xe5840234u, 0xffffffffu},
    {0xe2840f76u, 0xffffffffu}, {0xe28dd00cu, 0xffffffffu}, {0xe8bd4030u, 0xffffffffu},
    {0xea005711u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_PROP_DTOR_REL[] = {
    {0xe5940234u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu},
    {0xebfed78bu, 0xffffffffu}, {0xe5940308u, 0xffffffffu}, {0xe3a03000u, 0xffffffffu},
    {0xe5843234u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_SI_SVC_SETUP[] = {
    {0xe92d4ff0u, 0xffffffffu}, {0xe59f42a8u, 0xffffffffu}, {0xe59f52a8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe24dd0acu, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xe1d033f8u, 0xffffffffu}, {0xe3530002u, 0xffffffffu},
    {0xda000014u, 0xffffffffu}, {0xe3a0000fu, 0xffffffffu}, {0xebff265cu, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_LOC_DISPATCH[] = {
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe5900008u, 0xffffffffu},
    {0xeb00013cu, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu},
    {0xe5903004u, 0xffffffffu}, {0xe284101cu, 0xffffffffu}, {0xe2800004u, 0xffffffffu},
    {0xe5933008u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu}, {0xe3a00000u, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_TRACK_PAYLOAD[] = {
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe5900018u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xebfffe90u, 0xffffffffu}, {0xe5940018u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}, {0xeb00024cu, 0xffffffffu}, {0xe5840018u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu}, {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_TRACK_QUEUE[] = {
    {0xe5903018u, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x15802018u, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea003bc4u, 0xffffffffu},
    {0xeb000259u, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_PLAYBACK_PAYLOAD[] = {
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe590001cu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xebfffe91u, 0xffffffffu}, {0xe594001cu, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}, {0xeb00024eu, 0xffffffffu}, {0xe584001cu, 0xffffffffu},
    {0xe280001cu, 0xffffffffu}, {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_PLAYBACK_QUEUE[] = {
    {0xe590301cu, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x1580201cu, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea003be4u, 0xffffffffu},
    {0xeb00025bu, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_ELAPSED[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe1a05001u, 0xffffffffu},
    {0xeb000255u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu}, {0xe580501cu, 0xffffffffu}, {0xedc00b04u, 0xffffffffu},
    {0xe5802008u, 0xffffffffu}, {0xe8bd4070u, 0xffffffffu}, {0xea003bf3u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_TRACK_LAYOUT[] = {
    {0xe3a03000u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu}, {0xe5843028u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xe2846054u, 0xffffffffu}, {0xebffaad0u, 0xffffffffu},
    {0xe1a0000au, 0xffffffffu}, {0xe1a01007u, 0xffffffffu}, {0xe1a0500du, 0xffffffffu},
    {0xebffab32u, 0xffffffffu}, {0xe1a02008u, 0xffffffffu}, {0xe1a0300au, 0xffffffffu},
    {0xe28d8050u, 0xffffffffu}, {0xe1a0000du, 0xffffffffu}, {0xe1a01007u, 0xffffffffu},
    {0xebffaa6fu, 0xffffffffu}, {0xe28da060u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu},
    {0xe1a01006u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_PLAYBACK_LAYOUT[] = {
    {0xe280500cu, 0xffffffffu}, {0xe28d6010u, 0xffffffffu}, {0xe3a02000u, 0xffffffffu},
    {0xe1a01005u, 0xffffffffu}, {0xe5802008u, 0xffffffffu}, {0xe5832000u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe5832004u, 0xffffffffu}, {0xe28d4020u, 0xffffffffu},
    {0xebffaafbu, 0xffffffffu}, {0xe1a00004u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_LISTENER_DROP[] = {
    {0xe5902008u, 0xffffffffu}, {0xe590300cu, 0xffffffffu}, {0xe92d41f0u, 0xffffffffu},
    {0xe1923003u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_LISTENER_OWNER[] = {
    {0xe2840008u, 0xffffffffu}, {0xebff3195u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_LISTENER_RESOLVE[] = {
    {0xe92d4070u, 0xffffffffu}, {0xed2d8b02u, 0xffffffffu}, {0xe59f4050u, 0xffffffffu},
    {0xec410b18u, 0xffffffffu}, {0xe59f504cu, 0xffffffffu}, {0xe08f4004u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebffa57bu, 0xffffffffu}, {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu}, {0xebffa7e5u, 0xffffffffu}, {0xe59f3034u, 0xffffffffu},
    {0xec510b18u, 0xffffffffu}, {0xe7942003u, 0xffffffffu}, {0xeb002f78u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebffa73fu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebffa589u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xecbd8b02u, 0xffffffffu}, {0xe8bd8070u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_LISTENER_EXACT[] = {
    {0xeb0003dbu, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0afffff9u, 0xffffffffu},
    {0xe590301cu, 0xffffffffu}, {0xe285101cu, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe5933004u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_TARGET_0[] = {
    {0xe92d47f0u, 0xffffffffu}, {0xe59f40c8u, 0xffffffffu}, {0xe59f50c8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe1a07001u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebffa522u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_TARGET_1[] = {
    {0xe30f9fffu, 0xffffffffu}, {0xe0077009u, 0xffffffffu}, {0xe59c2000u, 0xffffffffu},
    {0xe5923000u, 0xffffffffu}, {0xe1530006u, 0xffffffffu}, {0x0a000014u, 0xffffffffu},
    {0xe3a03000u, 0xffffffffu}, {0xe2833001u, 0xffffffffu}, {0xe1530000u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_NP_TARGET_2[] = {
    {0xe5926008u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebffa6cfu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebffa519u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe8bd87f0u, 0xffffffffu}, {0xe5923004u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_LOCATION_CALLBACK[] = {
    {0xe5900008u, 0xffffffffu}, {0xe59f3068u, 0xffffffffu}, {0xe3500000u, 0xffffffffu},
    {0xe52de004u, 0xffffffffu}, {0xe08f3003u, 0xffffffffu}, {0xe24dd00cu, 0xffffffffu},
    {0x0a000005u, 0xffffffffu}, {0xe5902000u, 0xffffffffu}, {0xe3520000u, 0xffffffffu},
    {0x0a000002u, 0xffffffffu}, {0xe28dd00cu, 0xffffffffu}, {0xe49de004u, 0xffffffffu},
    {0xeaffff67u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0815_LOCATION_STRING[] = {
    {0xe28d5008u, 0xffffffffu}, {0xe1a01008u, 0xffffffffu}, {0xe1a00005u, 0xffffffffu},
    {0xebfe6537u, 0xffffffffu}, {0xe2850020u, 0xffffffffu}, {0xebfe62f8u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x1a000016u, 0xffffffffu}, {0xe3a02001u, 0xffffffffu},
    {0xe5dd300eu, 0xffffffffu}, {0xe3130001u, 0xffffffffu},
};

/* MU0816 (train P0816, seen on a JP-market unit; rel/CLU8_ASIA, 5.49.12 SR3) dio_manager 10c4396e: the CN
 * MU0815 code relinked (CDIOManager vtable 0x1a49e0). Manager, property,
 * SI and location code sit at the CN addresses; the now-playing cluster
 * moved by +0x126c/+0x1268. Arrays below are the words of the MU0816 copy for
 * the CN arrays that do not match as they are (branch displacements and
 * literal offsets only; every branch reaches the same code or PLT entry). */
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_INIT[] = {
    {0xe92d45f0u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe59f53a8u, 0xffffffffu},
    {0xe24dd01cu, 0xffffffffu}, {0xe1a06001u, 0xffffffffu}, {0xe1a08002u, 0xffffffffu},
    {0xe08f5005u, 0xffffffffu}, {0xebfef910u, 0xffffffffu}, {0xe5846050u, 0xffffffffu},
    {0xe59f3390u, 0xffffffffu}, {0xe3a00e31u, 0xffffffffu}, {0xe7957003u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe7eb6u, 0xffffffffu}, {0xe2841040u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xebffa33bu, 0xffffffffu}, {0xe3560000u, 0xffffffffu},
    {0xe5846038u, 0xffffffffu}, {0x0a000085u, 0xffffffffu}, {0xe3a00070u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe7eadu, 0xffffffffu}, {0xe1a06000u, 0xffffffffu},
    {0xebffc893u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_SI_SVC_SETUP[] = {
    {0xe92d4ff0u, 0xffffffffu}, {0xe59f42a8u, 0xffffffffu}, {0xe59f52a8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe24dd0acu, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xe1d033f8u, 0xffffffffu}, {0xe3530002u, 0xffffffffu},
    {0xda000014u, 0xffffffffu}, {0xe3a0000fu, 0xffffffffu}, {0xebff265du, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_NP_TRACK_QUEUE[] = {
    {0xe5903018u, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x15802018u, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea003729u, 0xffffffffu},
    {0xeb000259u, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_NP_PLAYBACK_QUEUE[] = {
    {0xe590301cu, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x1580201cu, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea003749u, 0xffffffffu},
    {0xeb00025bu, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_NP_ELAPSED[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe1a05001u, 0xffffffffu},
    {0xeb000255u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu}, {0xe580501cu, 0xffffffffu}, {0xedc00b04u, 0xffffffffu},
    {0xe5802008u, 0xffffffffu}, {0xe8bd4070u, 0xffffffffu}, {0xea003758u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_NP_TRACK_LAYOUT[] = {
    {0xe3a03000u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu}, {0xe5843028u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xe2846054u, 0xffffffffu}, {0xebffa635u, 0xffffffffu},
    {0xe1a0000au, 0xffffffffu}, {0xe1a01007u, 0xffffffffu}, {0xe1a0500du, 0xffffffffu},
    {0xebffa697u, 0xffffffffu}, {0xe1a02008u, 0xffffffffu}, {0xe1a0300au, 0xffffffffu},
    {0xe28d8050u, 0xffffffffu}, {0xe1a0000du, 0xffffffffu}, {0xe1a01007u, 0xffffffffu},
    {0xebffa5d4u, 0xffffffffu}, {0xe28da060u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu},
    {0xe1a01006u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_NP_PLAYBACK_LAYOUT[] = {
    {0xe280500cu, 0xffffffffu}, {0xe28d6010u, 0xffffffffu}, {0xe3a02000u, 0xffffffffu},
    {0xe1a01005u, 0xffffffffu}, {0xe5802008u, 0xffffffffu}, {0xe5832000u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe5832004u, 0xffffffffu}, {0xe28d4020u, 0xffffffffu},
    {0xebffa660u, 0xffffffffu}, {0xe1a00004u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_NP_LISTENER_OWNER[] = {
    {0xe2840008u, 0xffffffffu}, {0xebff362fu, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_NP_LISTENER_RESOLVE[] = {
    {0xe92d4070u, 0xffffffffu}, {0xed2d8b02u, 0xffffffffu}, {0xe59f4050u, 0xffffffffu},
    {0xec410b18u, 0xffffffffu}, {0xe59f504cu, 0xffffffffu}, {0xe08f4004u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebffa0e1u, 0xffffffffu}, {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu}, {0xebffa34bu, 0xffffffffu}, {0xe59f3034u, 0xffffffffu},
    {0xec510b18u, 0xffffffffu}, {0xe7942003u, 0xffffffffu}, {0xeb002adfu, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebffa2a5u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebffa0efu, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xecbd8b02u, 0xffffffffu}, {0xe8bd8070u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_NP_LISTENER_EXACT[] = {
    {0xeb0003dau, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0afffff9u, 0xffffffffu},
    {0xe590301cu, 0xffffffffu}, {0xe285101cu, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe5933004u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_NP_TARGET_0[] = {
    {0xe92d47f0u, 0xffffffffu}, {0xe59f40c8u, 0xffffffffu}, {0xe59f50c8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe1a07001u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebffa088u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_NP_TARGET_2[] = {
    {0xe5926008u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebffa235u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebffa07fu, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe8bd87f0u, 0xffffffffu}, {0xe5923004u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0816_LOC_DISPATCH[] = {
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe5900008u, 0xffffffffu},
    {0xebfffef0u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu},
    {0xe5903004u, 0xffffffffu}, {0xe284101cu, 0xffffffffu}, {0xe2800004u, 0xffffffffu},
    {0xe5933008u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu}, {0xe3a00000u, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu},
};

/* MU0818 (train P0818, seen on a CN-market unit; rel/CLU8_ASIA, 5.49.12 SR3) dio_manager 12acacae:
 * the MU0815 code rebuilt (CDIOManager vtable 0x1a4558). The manager
 * allocation grew to 0x568 and its constructor takes the init argument;
 * the controller field moved from +0x50 to +0x4c and the dtor release reads
 * +0x304. Manager, property, SI and location code sit 0x464..0x490 below the
 * MU0815 addresses; the now-playing cluster moved by +0x297c..+0x4f10. The
 * hook's object offsets (thread 0x1b0, geometry 0x268, property 0x1e8/0x1d9/
 * 0x234) match: StopAirPlay and the geometry code are the MU0815 words and
 * both property workers differ only in branch displacements. Arrays are the
 * MU0818 words at the addresses in the comments. */
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_WAIT_WRAP[] = { /* 0x158d84 */
    {0xe2800f76u, 0xffffffffu}, {0xe3a02000u, 0xffffffffu}, {0xea0077e3u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_SI_SVC_SETUP[] = { /* 0x166d70 */
    {0xe92d4ff0u, 0xffffffffu}, {0xe59f42a8u, 0xffffffffu}, {0xe59f52a8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe24dd0acu, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xe1d033f8u, 0xffffffffu}, {0xe3530002u, 0xffffffffu},
    {0xda000014u, 0xffffffffu}, {0xe3a0000fu, 0xffffffffu}, {0xebff2776u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_LOC_DISPATCH[] = { /* 0x12d760 */
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe5900008u, 0xffffffffu},
    {0xebffff59u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu},
    {0xe5903004u, 0xffffffffu}, {0xe284101cu, 0xffffffffu}, {0xe2800004u, 0xffffffffu},
    {0xe5933008u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu}, {0xe3a00000u, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_INIT[] = { /* 0x17246c */
    {0xe92d45f0u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe59f5360u, 0xffffffffu},
    {0xe24dd01cu, 0xffffffffu}, {0xe1a06001u, 0xffffffffu}, {0xe1a08002u, 0xffffffffu},
    {0xe08f5005u, 0xffffffffu}, {0xebfefa16u, 0xffffffffu}, {0xe584604cu, 0xffffffffu},
    {0xe59f3348u, 0xffffffffu}, {0xe3000568u, 0xffffffffu}, {0xe7957003u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe7fbcu, 0xffffffffu}, {0xe1a01008u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xebffa321u, 0xffffffffu}, {0xe3560000u, 0xffffffffu},
    {0xe5846038u, 0xffffffffu}, {0x0a00007bu, 0xffffffffu}, {0xe3a00070u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe7fb3u, 0xffffffffu}, {0xe1a06000u, 0xffffffffu},
    {0xebffc87cu, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_IFACE[] = { /* 0x15d95c */
    {0xe59f677cu, 0xffffffffu}, {0xe59fa784u, 0xffffffffu}, {0xe084c006u, 0xffffffffu},
    {0xe595000cu, 0xffffffffu}, {0xe3a08000u, 0xffffffffu}, {0xe28ccfabu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu}, {0xe1a01008u, 0xffffffffu}, {0xe59fc76cu, 0xffffffffu},
    {0xe3a03001u, 0xffffffffu}, {0xe794200au, 0xffffffffu}, {0xe084c00cu, 0xffffffffu},
    {0xe98d1100u, 0xffffffffu}, {0xe3e0c000u, 0xffffffffu}, {0xe58dc00cu, 0xffffffffu},
    {0xebfed2aeu, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_PROP_WORKER_A[] = { /* 0x1591f8 */
    {0xe3550000u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0x030e35cfu, 0xffffffffu},
    {0xe5841238u, 0xffffffffu}, {0x034f3fffu, 0xffffffffu}, {0xe5841234u, 0xffffffffu},
    {0x05843238u, 0xffffffffu}, {0x0a000006u, 0xffffffffu}, {0xe1a02005u, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu}, {0xe1a03001u, 0xffffffffu}, {0xe284cf8eu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu}, {0xebffffa5u, 0xffffffffu}, {0xe5840234u, 0xffffffffu},
    {0xe2840f76u, 0xffffffffu}, {0xe28dd00cu, 0xffffffffu}, {0xe8bd4030u, 0xffffffffu},
    {0xea007677u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_PROP_WORKER_B[] = { /* 0x160fac */
    {0xe3550000u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0x030e35cfu, 0xffffffffu},
    {0xe5841238u, 0xffffffffu}, {0x034f3fffu, 0xffffffffu}, {0xe5841234u, 0xffffffffu},
    {0x05843238u, 0xffffffffu}, {0x0a000006u, 0xffffffffu}, {0xe1a02005u, 0xffffffffu},
    {0xe1a00004u, 0xffffffffu}, {0xe1a03001u, 0xffffffffu}, {0xe284cf8eu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu}, {0xebfffcf4u, 0xffffffffu}, {0xe5840234u, 0xffffffffu},
    {0xe2840f76u, 0xffffffffu}, {0xe28dd00cu, 0xffffffffu}, {0xe8bd4030u, 0xffffffffu},
    {0xea00570au, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_PROP_DTOR_REL[] = { /* 0x15be78 */
    {0xe5940234u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu},
    {0xebfed8a7u, 0xffffffffu}, {0xe5940304u, 0xffffffffu}, {0xe3a03000u, 0xffffffffu},
    {0xe5843234u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_LOCATION_STRING[] = { /* 0x179108 */
    {0xe28d5008u, 0xffffffffu}, {0xe1a01008u, 0xffffffffu}, {0xe1a00005u, 0xffffffffu},
    {0xebfe665bu, 0xffffffffu}, {0xe2850020u, 0xffffffffu}, {0xebfe641cu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x1a000016u, 0xffffffffu}, {0xe3a02001u, 0xffffffffu},
    {0xe5dd300eu, 0xffffffffu}, {0xe3130001u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_TRACK_PAYLOAD[] = { /* 0x12a4b4 */
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe5900018u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xeb0007f5u, 0xffffffffu}, {0xe5940018u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}, {0xeb000463u, 0xffffffffu}, {0xe5840018u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu}, {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_TRACK_QUEUE[] = { /* 0x12a46c */
    {0xe5903018u, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x15802018u, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea003165u, 0xffffffffu},
    {0xeb000470u, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_PLAYBACK_PAYLOAD[] = { /* 0x12a434 */
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe590001cu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xeb0007f6u, 0xffffffffu}, {0xe594001cu, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}, {0xeb000465u, 0xffffffffu}, {0xe584001cu, 0xffffffffu},
    {0xe280001cu, 0xffffffffu}, {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_PLAYBACK_QUEUE[] = { /* 0x12a3ec */
    {0xe590301cu, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x1580201cu, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea003185u, 0xffffffffu},
    {0xeb000472u, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_ELAPSED[] = { /* 0x12a3bc */
    {0xe92d4070u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe1a05001u, 0xffffffffu},
    {0xeb00046cu, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu}, {0xe580501cu, 0xffffffffu}, {0xedc00b04u, 0xffffffffu},
    {0xe5802008u, 0xffffffffu}, {0xe8bd4070u, 0xffffffffu}, {0xea003194u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_TRACK_LAYOUT[] = { /* 0x12c4f4 */
    {0xe3a03000u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu}, {0xe5843028u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xe2846054u, 0xffffffffu}, {0xebff970cu, 0xffffffffu},
    {0xe1a0000au, 0xffffffffu}, {0xe1a01007u, 0xffffffffu}, {0xe1a0500du, 0xffffffffu},
    {0xebff976eu, 0xffffffffu}, {0xe1a02008u, 0xffffffffu}, {0xe1a0300au, 0xffffffffu},
    {0xe28d8050u, 0xffffffffu}, {0xe1a0000du, 0xffffffffu}, {0xe1a01007u, 0xffffffffu},
    {0xebff96abu, 0xffffffffu}, {0xe28da060u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu},
    {0xe1a01006u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_PLAYBACK_LAYOUT[] = { /* 0x12c438 */
    {0xe280500cu, 0xffffffffu}, {0xe28d6010u, 0xffffffffu}, {0xe3a02000u, 0xffffffffu},
    {0xe1a01005u, 0xffffffffu}, {0xe5802008u, 0xffffffffu}, {0xe5832000u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe5832004u, 0xffffffffu}, {0xe28d4020u, 0xffffffffu},
    {0xebff9737u, 0xffffffffu}, {0xe1a00004u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_LISTENER_OWNER[] = { /* 0x15c078 */
    {0xe2840008u, 0xffffffffu}, {0xebff39f1u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_LISTENER_RESOLVE[] = { /* 0x12a88c */
    {0xe92d4070u, 0xffffffffu}, {0xed2d8b02u, 0xffffffffu}, {0xe59f4050u, 0xffffffffu},
    {0xec410b18u, 0xffffffffu}, {0xe59f504cu, 0xffffffffu}, {0xe08f4004u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebff9e39u, 0xffffffffu}, {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu}, {0xebffa0a3u, 0xffffffffu}, {0xe59f3034u, 0xffffffffu},
    {0xec510b18u, 0xffffffffu}, {0xe7942003u, 0xffffffffu}, {0xeb002837u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebff9ffdu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebff9e47u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xecbd8b02u, 0xffffffffu}, {0xe8bd8070u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_LISTENER_EXACT[] = { /* 0x12af4c */
    {0xebfffea7u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0afffff9u, 0xffffffffu},
    {0xe590301cu, 0xffffffffu}, {0xe285101cu, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe5933004u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_TARGET_0[] = { /* 0x12a9f0 */
    {0xe92d47f0u, 0xffffffffu}, {0xe59f40c8u, 0xffffffffu}, {0xe59f50c8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe1a07001u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebff9de0u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU0818_NP_TARGET_2[] = { /* 0x12aa88 */
    {0xe5926008u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebff9f8du, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebff9dd7u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe8bd87f0u, 0xffffffffu}, {0xe5923004u, 0xffffffffu},
};


/* MU1101 (train P1101, seen on a CN-market unit; dev/main, 5.51.6 SR1) dio_manager 17bde898: the ER
 * MU1394 code relinked, with the same CDIOManager vtable (0x1a6560) and the
 * same manager, property, SI and location code at the ER addresses. Only the
 * now-playing cluster moved (-0x4ae8, -0x5f9c, -0x5770, -0x6c28); the ER
 * group-H row is tried first and this row only when the ER row does not
 * match. Words differ from ER only in branch displacements. */
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_TRACK_PAYLOAD[] = {
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe5900018u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xeb0002c2u, 0xffffffffu}, {0xe5940018u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}, {0xebfffc0du, 0xffffffffu}, {0xe5840018u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu}, {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_TRACK_QUEUE[] = {
    {0xe5903018u, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x15802018u, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea004387u, 0xffffffffu},
    {0xebfffc1au, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_PLAYBACK_PAYLOAD[] = {
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe590001cu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xeb0002c3u, 0xffffffffu}, {0xe594001cu, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}, {0xebfffc11u, 0xffffffffu}, {0xe584001cu, 0xffffffffu},
    {0xe280001cu, 0xffffffffu}, {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_PLAYBACK_QUEUE[] = {
    {0xe590301cu, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x1580201cu, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea0043a7u, 0xffffffffu},
    {0xebfffc1eu, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_ELAPSED[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe1a05001u, 0xffffffffu},
    {0xebfffc1au, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu}, {0xe580501cu, 0xffffffffu}, {0xedc00b04u, 0xffffffffu},
    {0xe5802008u, 0xffffffffu}, {0xe8bd4070u, 0xffffffffu}, {0xea0043b6u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_TRACK_LAYOUT[] = {
    {0xe3a03000u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu}, {0xe5843028u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xe2846054u, 0xffffffffu}, {0xebffb79du, 0xffffffffu},
    {0xe1a0000au, 0xffffffffu}, {0xe1a01007u, 0xffffffffu}, {0xe1a0500du, 0xffffffffu},
    {0xebffb7fcu, 0xffffffffu}, {0xe1a02008u, 0xffffffffu}, {0xe1a0300au, 0xffffffffu},
    {0xe28d8050u, 0xffffffffu}, {0xe1a0000du, 0xffffffffu}, {0xe1a01007u, 0xffffffffu},
    {0xebffb73cu, 0xffffffffu}, {0xe28da060u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu},
    {0xe1a01006u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_PLAYBACK_LAYOUT[] = {
    {0xe280500cu, 0xffffffffu}, {0xe28d6010u, 0xffffffffu}, {0xe3a02000u, 0xffffffffu},
    {0xe1a01005u, 0xffffffffu}, {0xe5802008u, 0xffffffffu}, {0xe5832000u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe5832004u, 0xffffffffu}, {0xe28d4020u, 0xffffffffu},
    {0xebffb7c8u, 0xffffffffu}, {0xe1a00004u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_LISTENER_OWNER[] = {
    {0xe2840008u, 0xffffffffu}, {0xebff1b6bu, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_LISTENER_RESOLVE[] = {
    {0xe92d4070u, 0xffffffffu}, {0xed2d8b02u, 0xffffffffu}, {0xe59f4050u, 0xffffffffu},
    {0xec410b18u, 0xffffffffu}, {0xe59f504cu, 0xffffffffu}, {0xe08f4004u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebffbc90u, 0xffffffffu}, {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu}, {0xebffbef1u, 0xffffffffu}, {0xe59f3034u, 0xffffffffu},
    {0xec510b18u, 0xffffffffu}, {0xe7942003u, 0xffffffffu}, {0xeb003d00u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebffbe4eu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebffbc9bu, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xecbd8b02u, 0xffffffffu}, {0xe8bd8070u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_LISTENER_EXACT[] = {
    {0xeb000206u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0afffff9u, 0xffffffffu},
    {0xe590301cu, 0xffffffffu}, {0xe285101cu, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe5933018u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_TARGET_0[] = {
    {0xe92d47f0u, 0xffffffffu}, {0xe59f40c8u, 0xffffffffu}, {0xe59f50c8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe1a07001u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebffbc37u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1101_NP_TARGET_2[] = {
    {0xe5926008u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebffbddeu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebffbc2bu, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe8bd87f0u, 0xffffffffu}, {0xe5923004u, 0xffffffffu},
};

static const struct dio_arm_word DIO_SIG_NP_TRACK[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe1a05001u, 0xffffffffu}, {0xe1a06000u, 0xffffffffu}, {0xeb000000u, 0xff000000u},
    {0xe1a01005u, 0xffffffffu}, {0xedd60b04u, 0xffffffffu}, {0xe5962008u, 0xffffffffu}, {0xe4d13004u, 0xffffffffu},
    {0xe1a04000u, 0xffffffffu}, {0xe2800020u, 0xffffffffu}, {0xedc40b04u, 0xffffffffu}, {0xe5842008u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_NP_PLAYBACK[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe1a05001u, 0xffffffffu}, {0xe1a06000u, 0xffffffffu}, {0xeb000000u, 0xff000000u},
    {0xe595c000u, 0xffffffffu}, {0xedd60b04u, 0xffffffffu}, {0xe596e008u, 0xffffffffu}, {0xe285100cu, 0xffffffffu},
    {0xe995000cu, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe2800028u, 0xffffffffu}, {0xedc40b04u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_NP_ELAPSED[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe1a05001u, 0xffffffffu}, {0xeb000000u, 0xff000000u},
    {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xe580501cu, 0xffffffffu},
    {0xedc00b04u, 0xffffffffu}, {0xe5802008u, 0xffffffffu}, {0xe8bd4070u, 0xffffffffu}, {0xea000000u, 0xff000000u}
};
static const struct dio_arm_word DIO_SIG_NP_REG_CALL[] = {
    {0xe000200au, 0xffffffffu}, {0xe001300bu, 0xffffffffu}, {0xe1a00008u, 0xffffffffu}, {0xe1c42ff8u, 0xffffffffu},
    {0xeb000000u, 0xff000000u}, {0xe59d0008u, 0xffffffffu}, {0xeb000000u, 0xff000000u}, {0xe1a03001u, 0xffffffffu},
    {0xe00bb001u, 0xffffffffu}, {0xe59f1000u, 0xfffff000u}, {0xe1a02000u, 0xffffffffu}, {0xe00aa000u, 0xffffffffu}
};
static const struct dio_arm_word DIO_SIG_NP_RESOLVE[] = {
    {0xe92d47f0u, 0xffffffffu}, {0xe59f4000u, 0xfffff000u}, {0xe59f5000u, 0xfffff000u}, {0xe1a06000u, 0xffffffffu},
    {0xe08f4004u, 0xffffffffu}, {0xe1a07001u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xeb000000u, 0xff000000u},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xff000000u}, {0xeb000000u, 0xff000000u}, {0xe59fe000u, 0xfffff000u}
};

#define DIO_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

static int dio_read_u32(const uint8_t *mem, uint32_t base_va, uint32_t size,
                        uint32_t va, uint32_t *out)
{
    uint32_t off;
    if (!mem || size < 4u || va < base_va) return 0;
    off = va - base_va;
    if ((off & 3u) != 0u || off > size - 4u) return 0;
    memcpy(out, mem + off, 4u);
    return 1;
}

static int dio_decode_branch(uint32_t pc, uint32_t insn, uint32_t *target)
{
    uint32_t imm24;
    if ((insn & 0x0e000000u) != 0x0a000000u) return 0;
    imm24 = insn & 0x00ffffffu;
    if (imm24 & 0x00800000u) imm24 |= 0xff000000u;
    *target = pc + 8u + (imm24 << 2);
    return 1;
}

static int dio_match_at(const uint8_t *rx_mem, uint32_t rx_va, uint32_t rx_size,
                        uint32_t va, const struct dio_arm_word *pat, size_t n)
{
    size_t i;
    uint32_t off;
    if (!rx_mem || n == 0 || va < rx_va || rx_size < n * 4u) return 0;
    off = va - rx_va;
    if ((off & 3u) != 0u || off > rx_size - (uint32_t)(n * 4u)) return 0;
    for (i = 0; i < n; ++i) {
        uint32_t w;
        memcpy(&w, rx_mem + off + i * 4u, 4u);
        if ((w & pat[i].mask) != pat[i].value) return 0;
    }
    return 1;
}

static size_t dio_scan_sig(const uint8_t *rx_mem, uint32_t rx_va, uint32_t rx_size,
                           const struct dio_arm_word *pat, size_t n,
                           uint32_t *hits, size_t max_hits)
{
    size_t count = 0;
    uint32_t words;
    uint32_t i;
    if (!rx_mem || n == 0 || rx_size < n * 4u) return 0;
    words = rx_size / 4u;
    for (i = 0; i + (uint32_t)n <= words; ++i) {
        uint32_t w0;
        size_t j;
        memcpy(&w0, rx_mem + i * 4u, 4u);
        if ((w0 & pat[0].mask) != pat[0].value) continue;
        for (j = 1; j < n; ++j) {
            uint32_t wj;
            memcpy(&wj, rx_mem + (i + (uint32_t)j) * 4u, 4u);
            if ((wj & pat[j].mask) != pat[j].value) break;
        }
        if (j == n) {
            if (count < max_hits) hits[count] = rx_va + i * 4u;
            ++count;
        }
    }
    return count;
}

static int dio_scan_unique(const uint8_t *rx_mem, uint32_t rx_va, uint32_t rx_size,
                           const struct dio_arm_word *pat, size_t n, uint32_t *out)
{
    uint32_t hit = 0;
    if (dio_scan_sig(rx_mem, rx_va, rx_size, pat, n, &hit, 1u) != 1u) return 0;
    *out = hit;
    return 1;
}

static int dio_scan_unique_bytes(const uint8_t *mem, uint32_t base_va, uint32_t size,
                                 const uint8_t *needle, size_t nlen, uint32_t *out)
{
    size_t count = 0;
    uint32_t i;
    if (!mem || !needle || nlen == 0 || size < nlen) return 0;
    for (i = 0; i <= size - (uint32_t)nlen; ++i) {
        if (mem[i] == needle[0] && memcmp(mem + i, needle, nlen) == 0) {
            *out = base_va + i;
            if (++count > 1u) return 0;
        }
    }
    return count == 1u;
}

/* 0.7.15: CIAP2ClientEventProxy telephony slot getter and queue. Same words
 * in all seven PCM4 dio_manager files once branch targets are masked; the
 * slot offset (0x20 phone info, 0x24 call info) is exact. */
#define DIO_TEL_GETTER(slot) { \
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe5900000u | (slot), 0xffffffffu}, \
    {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu}, {0xe280001cu, 0xffffffffu}, \
    {0xeb000000u, 0xff000000u}, {0xe5940000u | (slot), 0xffffffffu}, {0xe280001cu, 0xffffffffu}, \
    {0xe8bd8010u, 0xffffffffu}, {0xeb000000u, 0xff000000u}, {0xe5840000u | (slot), 0xffffffffu}, \
    {0xe280001cu, 0xffffffffu}, {0xe8bd8010u, 0xffffffffu} }
#define DIO_TEL_QUEUE(slot) { \
    {0xe5903000u | (slot), 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu}, \
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x15802000u | (slot), 0xffffffffu}, \
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu}, \
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu}, \
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea000000u, 0xff000000u}, \
    {0xeb000000u, 0xff000000u}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu} }
static const struct dio_arm_word DIO_SIG_TEL_PHONE_PAYLOAD[] = DIO_TEL_GETTER(0x20u);
static const struct dio_arm_word DIO_SIG_TEL_CALL_PAYLOAD[] = DIO_TEL_GETTER(0x24u);
static const struct dio_arm_word DIO_SIG_TEL_PHONE_QUEUE[] = DIO_TEL_QUEUE(0x20u);
static const struct dio_arm_word DIO_SIG_TEL_CALL_QUEUE[] = DIO_TEL_QUEUE(0x24u);

/* Branch target of the instruction at va, or 0. */
static uint32_t dio_branch_at(const uint8_t *rx_mem, uint32_t rx_va, uint32_t rx_size, uint32_t va)
{
    uint32_t insn, target;
    if (!dio_read_u32(rx_mem, rx_va, rx_size, va, &insn) || !dio_decode_branch(va, insn, &target)) return 0;
    return target;
}

/* 0.7.15: the telephony functions sit at fixed distances below np_elapsed
 * (phone payload -0x38, phone queue -0x80, call payload -0xb8, call queue
 * -0x100). Each must match its signature; both getters' allocators must ask
 * for the event size (0x50 phone, 0xa0 call: "mov r0,#size" at
 * allocator+0x10); both queues must post through the same function as the
 * Now Playing track queue. Any mismatch leaves the four fields 0. */
static void dio_resolve_telephony(const uint8_t *rx_mem, uint32_t rx_va, uint32_t rx_size,
                                  uint32_t np_elapsed, uint32_t np_track_queue,
                                  struct dio_symbols *out)
{
    uint32_t pp = np_elapsed - 0x38u, pq = np_elapsed - 0x80u;
    uint32_t cp = np_elapsed - 0xb8u, cq = np_elapsed - 0x100u;
    uint32_t post, alloc, insn;
    if (np_elapsed < rx_va + 0x100u) return;
    if (!dio_match_at(rx_mem, rx_va, rx_size, pp, DIO_SIG_TEL_PHONE_PAYLOAD, DIO_ARRAY_LEN(DIO_SIG_TEL_PHONE_PAYLOAD)) ||
        !dio_match_at(rx_mem, rx_va, rx_size, pq, DIO_SIG_TEL_PHONE_QUEUE, DIO_ARRAY_LEN(DIO_SIG_TEL_PHONE_QUEUE)) ||
        !dio_match_at(rx_mem, rx_va, rx_size, cp, DIO_SIG_TEL_CALL_PAYLOAD, DIO_ARRAY_LEN(DIO_SIG_TEL_CALL_PAYLOAD)) ||
        !dio_match_at(rx_mem, rx_va, rx_size, cq, DIO_SIG_TEL_CALL_QUEUE, DIO_ARRAY_LEN(DIO_SIG_TEL_CALL_QUEUE)))
        return;
    /* Allocators: the "bl" at getter+0x28 (slot empty) and its size. */
    alloc = dio_branch_at(rx_mem, rx_va, rx_size, pp + 0x28u);
    if (!alloc || !dio_read_u32(rx_mem, rx_va, rx_size, alloc + 0x10u, &insn) || insn != 0xe3a00050u) return;
    alloc = dio_branch_at(rx_mem, rx_va, rx_size, cp + 0x28u);
    if (!alloc || !dio_read_u32(rx_mem, rx_va, rx_size, alloc + 0x10u, &insn) || insn != 0xe3a000a0u) return;
    /* Post function: the tail "b" at queue+0x38, same as the track queue's. */
    post = dio_branch_at(rx_mem, rx_va, rx_size, np_track_queue + 0x38u);
    if (!post || dio_branch_at(rx_mem, rx_va, rx_size, pq + 0x38u) != post ||
        dio_branch_at(rx_mem, rx_va, rx_size, cq + 0x38u) != post) return;
    out->tel_phone_payload = pp;
    out->tel_phone = pq;
    out->tel_call_payload = cp;
    out->tel_call = cq;
}

/* Group H rows: payload, queue, playback payload, playback queue, elapsed,
 * the two layouts, listener drop/owner/resolve/exact, and the three targets,
 * in that order. Every entry must match exactly at its address. */
struct dio_np_sig { uint32_t at; const struct dio_arm_word *sig; size_t len; };
#define DIO_NP(addr, arr) { addr, arr, DIO_ARRAY_LEN(arr) }

static const struct dio_np_sig DIO_NP_MU1476[14] = {
    DIO_NP(0x125f80u, DIO_SIG_PCM4_NP_TRACK_PAYLOAD),
    DIO_NP(0x125f38u, DIO_SIG_PCM4_NP_TRACK_QUEUE),
    DIO_NP(0x125f00u, DIO_SIG_PCM4_NP_PLAYBACK_PAYLOAD),
    DIO_NP(0x125eb8u, DIO_SIG_PCM4_NP_PLAYBACK_QUEUE),
    DIO_NP(0x125e88u, DIO_SIG_PCM4_NP_ELAPSED),
    DIO_NP(0x1273f8u, DIO_SIG_PCM4_NP_TRACK_LAYOUT),
    DIO_NP(0x12733cu, DIO_SIG_PCM4_NP_PLAYBACK_LAYOUT),
    DIO_NP(0x1261c8u, DIO_SIG_PCM4_NP_LISTENER_DROP),
    DIO_NP(0x15cae0u, DIO_SIG_PCM4_NP_LISTENER_OWNER),
    DIO_NP(0x126400u, DIO_SIG_PCM4_NP_LISTENER_RESOLVE),
    DIO_NP(0x1259bcu, DIO_SIG_PCM4_NP_LISTENER_EXACT),
    DIO_NP(0x126564u, DIO_SIG_PCM4_NP_TARGET_0),
    DIO_NP(0x1265b0u, DIO_SIG_PCM4_NP_TARGET_1),
    DIO_NP(0x1265fcu, DIO_SIG_PCM4_NP_TARGET_2),
};

static const struct dio_np_sig DIO_NP_MU0815[14] = {
    DIO_NP(0x127b38u, DIO_SIG_PCM4_MU0815_NP_TRACK_PAYLOAD),
    DIO_NP(0x127af0u, DIO_SIG_PCM4_MU0815_NP_TRACK_QUEUE),
    DIO_NP(0x127ab8u, DIO_SIG_PCM4_MU0815_NP_PLAYBACK_PAYLOAD),
    DIO_NP(0x127a70u, DIO_SIG_PCM4_MU0815_NP_PLAYBACK_QUEUE),
    DIO_NP(0x127a40u, DIO_SIG_PCM4_MU0815_NP_ELAPSED),
    DIO_NP(0x1275e4u, DIO_SIG_PCM4_MU0815_NP_TRACK_LAYOUT),
    DIO_NP(0x127528u, DIO_SIG_PCM4_MU0815_NP_PLAYBACK_LAYOUT),
    DIO_NP(0x128998u, DIO_SIG_PCM4_MU0815_NP_LISTENER_DROP),
    DIO_NP(0x15c4e0u, DIO_SIG_PCM4_MU0815_NP_LISTENER_OWNER),
    DIO_NP(0x128b84u, DIO_SIG_PCM4_MU0815_NP_LISTENER_RESOLVE),
    DIO_NP(0x127d74u, DIO_SIG_PCM4_MU0815_NP_LISTENER_EXACT),
    DIO_NP(0x128ce8u, DIO_SIG_PCM4_MU0815_NP_TARGET_0),
    DIO_NP(0x128d34u, DIO_SIG_PCM4_MU0815_NP_TARGET_1),
    DIO_NP(0x128d80u, DIO_SIG_PCM4_MU0815_NP_TARGET_2),
};

static const struct dio_np_sig DIO_NP_MU0816[14] = {
    DIO_NP(0x128da4u, DIO_SIG_PCM4_MU0815_NP_TRACK_PAYLOAD),
    DIO_NP(0x128d5cu, DIO_SIG_PCM4_MU0816_NP_TRACK_QUEUE),
    DIO_NP(0x128d24u, DIO_SIG_PCM4_MU0815_NP_PLAYBACK_PAYLOAD),
    DIO_NP(0x128cdcu, DIO_SIG_PCM4_MU0816_NP_PLAYBACK_QUEUE),
    DIO_NP(0x128cacu, DIO_SIG_PCM4_MU0816_NP_ELAPSED),
    DIO_NP(0x128850u, DIO_SIG_PCM4_MU0816_NP_TRACK_LAYOUT),
    DIO_NP(0x128794u, DIO_SIG_PCM4_MU0816_NP_PLAYBACK_LAYOUT),
    DIO_NP(0x129c00u, DIO_SIG_PCM4_MU0815_NP_LISTENER_DROP),
    DIO_NP(0x15c4e0u, DIO_SIG_PCM4_MU0816_NP_LISTENER_OWNER),
    DIO_NP(0x129decu, DIO_SIG_PCM4_MU0816_NP_LISTENER_RESOLVE),
    DIO_NP(0x128fe0u, DIO_SIG_PCM4_MU0816_NP_LISTENER_EXACT),
    DIO_NP(0x129f50u, DIO_SIG_PCM4_MU0816_NP_TARGET_0),
    DIO_NP(0x129f9cu, DIO_SIG_PCM4_MU0815_NP_TARGET_1),
    DIO_NP(0x129fe8u, DIO_SIG_PCM4_MU0816_NP_TARGET_2),
};

static const struct dio_np_sig DIO_NP_MU0818[14] = {
    DIO_NP(0x12a4b4u, DIO_SIG_PCM4_MU0818_NP_TRACK_PAYLOAD),
    DIO_NP(0x12a46cu, DIO_SIG_PCM4_MU0818_NP_TRACK_QUEUE),
    DIO_NP(0x12a434u, DIO_SIG_PCM4_MU0818_NP_PLAYBACK_PAYLOAD),
    DIO_NP(0x12a3ecu, DIO_SIG_PCM4_MU0818_NP_PLAYBACK_QUEUE),
    DIO_NP(0x12a3bcu, DIO_SIG_PCM4_MU0818_NP_ELAPSED),
    DIO_NP(0x12c4f4u, DIO_SIG_PCM4_MU0818_NP_TRACK_LAYOUT),
    DIO_NP(0x12c438u, DIO_SIG_PCM4_MU0818_NP_PLAYBACK_LAYOUT),
    DIO_NP(0x12a6a0u, DIO_SIG_PCM4_MU0815_NP_LISTENER_DROP),
    DIO_NP(0x15c078u, DIO_SIG_PCM4_MU0818_NP_LISTENER_OWNER),
    DIO_NP(0x12a88cu, DIO_SIG_PCM4_MU0818_NP_LISTENER_RESOLVE),
    DIO_NP(0x12af4cu, DIO_SIG_PCM4_MU0818_NP_LISTENER_EXACT),
    DIO_NP(0x12a9f0u, DIO_SIG_PCM4_MU0818_NP_TARGET_0),
    DIO_NP(0x12aa3cu, DIO_SIG_PCM4_MU0815_NP_TARGET_1),
    DIO_NP(0x12aa88u, DIO_SIG_PCM4_MU0818_NP_TARGET_2),
};

static const struct dio_np_sig DIO_NP_MU1394[14] = {
    DIO_NP(0x128bfcu, DIO_SIG_PCM4_MU1394_NP_TRACK_PAYLOAD),
    DIO_NP(0x128bb4u, DIO_SIG_PCM4_MU1394_NP_TRACK_QUEUE),
    DIO_NP(0x128b7cu, DIO_SIG_PCM4_MU1394_NP_PLAYBACK_PAYLOAD),
    DIO_NP(0x128b34u, DIO_SIG_PCM4_MU1394_NP_PLAYBACK_QUEUE),
    DIO_NP(0x128b04u, DIO_SIG_PCM4_MU1394_NP_ELAPSED),
    DIO_NP(0x12ac24u, DIO_SIG_PCM4_MU1394_NP_TRACK_LAYOUT),
    DIO_NP(0x12ab68u, DIO_SIG_PCM4_MU1394_NP_PLAYBACK_LAYOUT),
    DIO_NP(0x128e40u, DIO_SIG_PCM4_MU1394_NP_LISTENER_DROP),
    DIO_NP(0x15caf8u, DIO_SIG_PCM4_MU1394_NP_LISTENER_OWNER),
    DIO_NP(0x129078u, DIO_SIG_PCM4_MU1394_NP_LISTENER_RESOLVE),
    DIO_NP(0x129e74u, DIO_SIG_PCM4_MU1394_NP_LISTENER_EXACT),
    DIO_NP(0x1291dcu, DIO_SIG_PCM4_MU1394_NP_TARGET_0),
    DIO_NP(0x129228u, DIO_SIG_PCM4_MU1394_NP_TARGET_1),
    DIO_NP(0x129274u, DIO_SIG_PCM4_MU1394_NP_TARGET_2),
};

static const struct dio_np_sig DIO_NP_MU1101[14] = {
    DIO_NP(0x124114u, DIO_SIG_PCM4_MU1101_NP_TRACK_PAYLOAD),
    DIO_NP(0x1240ccu, DIO_SIG_PCM4_MU1101_NP_TRACK_QUEUE),
    DIO_NP(0x124094u, DIO_SIG_PCM4_MU1101_NP_PLAYBACK_PAYLOAD),
    DIO_NP(0x12404cu, DIO_SIG_PCM4_MU1101_NP_PLAYBACK_QUEUE),
    DIO_NP(0x12401cu, DIO_SIG_PCM4_MU1101_NP_ELAPSED),
    DIO_NP(0x124c88u, DIO_SIG_PCM4_MU1101_NP_TRACK_LAYOUT),
    DIO_NP(0x124bccu, DIO_SIG_PCM4_MU1101_NP_PLAYBACK_LAYOUT),
    DIO_NP(0x1236d0u, DIO_SIG_PCM4_MU1394_NP_LISTENER_DROP),
    DIO_NP(0x15caf8u, DIO_SIG_PCM4_MU1101_NP_LISTENER_OWNER),
    DIO_NP(0x123908u, DIO_SIG_PCM4_MU1101_NP_LISTENER_RESOLVE),
    DIO_NP(0x12324cu, DIO_SIG_PCM4_MU1101_NP_LISTENER_EXACT),
    DIO_NP(0x123a6cu, DIO_SIG_PCM4_MU1101_NP_TARGET_0),
    DIO_NP(0x123ab8u, DIO_SIG_PCM4_MU1394_NP_TARGET_1),
    DIO_NP(0x123b04u, DIO_SIG_PCM4_MU1101_NP_TARGET_2),
};

/* MU1022 (seen on a CN-market unit; dev/main, 5.51.6 SR1) dio_manager 5b2814bc: the
 * MU1101 code relinked, with the MU1394 CDIOManager vtable (0x1a6560). The
 * manager, property, SI and location code sit at the MU1476 addresses (MU1101
 * - 0x18) with MU1101 instruction words; the now-playing cluster sits at
 * MU1101 - 8. Arrays below differ from MU1101 only in branch displacements,
 * each checked to reach the same function or import. */
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_INIT[] = {
    {0xe92d45f0u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe59f5360u, 0xffffffffu},
    {0xe24dd01cu, 0xffffffffu}, {0xe1a06001u, 0xffffffffu}, {0xe1a08002u, 0xffffffffu},
    {0xe08f5005u, 0xffffffffu}, {0xebfef12bu, 0xffffffffu}, {0xe584604cu, 0xffffffffu},
    {0xe59f3348u, 0xffffffffu}, {0xe3a00d16u, 0xffffffffu}, {0xe7957003u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe8063u, 0xffffffffu}, {0xe1a01008u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xebffa0c8u, 0xffffffffu}, {0xe3560000u, 0xffffffffu},
    {0xe5846038u, 0xffffffffu}, {0x0a00007bu, 0xffffffffu}, {0xe3a00070u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe805au, 0xffffffffu}, {0xe1a06000u, 0xffffffffu},
    {0xebffc85bu, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_IFACE[] = {
    {0xe59f677cu, 0xffffffffu}, {0xe59fa784u, 0xffffffffu}, {0xe084c006u, 0xffffffffu},
    {0xe595000cu, 0xffffffffu}, {0xe3a08000u, 0xffffffffu}, {0xe28ccfabu, 0xffffffffu},
    {0xe58dc000u, 0xffffffffu}, {0xe1a01008u, 0xffffffffu}, {0xe59fc76cu, 0xffffffffu},
    {0xe3a03001u, 0xffffffffu}, {0xe794200au, 0xffffffffu}, {0xe084c00cu, 0xffffffffu},
    {0xe98d1100u, 0xffffffffu}, {0xe3e0c000u, 0xffffffffu}, {0xe58dc00cu, 0xffffffffu},
    {0xebfed691u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_PROP_DTOR_REL[] = {
    {0xe5940234u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu},
    {0xebfed897u, 0xffffffffu}, {0xe5940314u, 0xffffffffu}, {0xe3a03000u, 0xffffffffu},
    {0xe5843234u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_SI_SVC_SETUP[] = {
    {0xe92d4ff0u, 0xffffffffu}, {0xe59f42a8u, 0xffffffffu}, {0xe59f52a8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe24dd0acu, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xe1d033f8u, 0xffffffffu}, {0xe3530002u, 0xffffffffu},
    {0xda000014u, 0xffffffffu}, {0xe3a0000fu, 0xffffffffu}, {0xebff1ea9u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_NP_TRACK_QUEUE[] = {
    {0xe5903018u, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x15802018u, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea004383u, 0xffffffffu},
    {0xebfffc1au, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_NP_PLAYBACK_QUEUE[] = {
    {0xe590301cu, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x1580201cu, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea0043a3u, 0xffffffffu},
    {0xebfffc1eu, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_NP_ELAPSED[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe1a05001u, 0xffffffffu},
    {0xebfffc1au, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu}, {0xe580501cu, 0xffffffffu}, {0xedc00b04u, 0xffffffffu},
    {0xe5802008u, 0xffffffffu}, {0xe8bd4070u, 0xffffffffu}, {0xea0043b2u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_NP_TRACK_LAYOUT[] = {
    {0xe3a03000u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu}, {0xe5843028u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xe2846054u, 0xffffffffu}, {0xebffb79cu, 0xffffffffu},
    {0xe1a0000au, 0xffffffffu}, {0xe1a01007u, 0xffffffffu}, {0xe1a0500du, 0xffffffffu},
    {0xebffb7fbu, 0xffffffffu}, {0xe1a02008u, 0xffffffffu}, {0xe1a0300au, 0xffffffffu},
    {0xe28d8050u, 0xffffffffu}, {0xe1a0000du, 0xffffffffu}, {0xe1a01007u, 0xffffffffu},
    {0xebffb73bu, 0xffffffffu}, {0xe28da060u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu},
    {0xe1a01006u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_NP_PLAYBACK_LAYOUT[] = {
    {0xe280500cu, 0xffffffffu}, {0xe28d6010u, 0xffffffffu}, {0xe3a02000u, 0xffffffffu},
    {0xe1a01005u, 0xffffffffu}, {0xe5802008u, 0xffffffffu}, {0xe5832000u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe5832004u, 0xffffffffu}, {0xe28d4020u, 0xffffffffu},
    {0xebffb7c7u, 0xffffffffu}, {0xe1a00004u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_NP_LISTENER_OWNER[] = {
    {0xe2840008u, 0xffffffffu}, {0xebff1b6fu, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_NP_LISTENER_RESOLVE[] = {
    {0xe92d4070u, 0xffffffffu}, {0xed2d8b02u, 0xffffffffu}, {0xe59f4050u, 0xffffffffu},
    {0xec410b18u, 0xffffffffu}, {0xe59f504cu, 0xffffffffu}, {0xe08f4004u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebffbc8fu, 0xffffffffu}, {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu}, {0xebffbef0u, 0xffffffffu}, {0xe59f3034u, 0xffffffffu},
    {0xec510b18u, 0xffffffffu}, {0xe7942003u, 0xffffffffu}, {0xeb003cfbu, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebffbe4du, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebffbc9au, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xecbd8b02u, 0xffffffffu}, {0xe8bd8070u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_NP_TARGET_0[] = {
    {0xe92d47f0u, 0xffffffffu}, {0xe59f40c8u, 0xffffffffu}, {0xe59f50c8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe1a07001u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebffbc36u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1022_NP_TARGET_2[] = {
    {0xe5926008u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebffbdddu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebffbc2au, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe8bd87f0u, 0xffffffffu}, {0xe5923004u, 0xffffffffu},
};
static const struct dio_np_sig DIO_NP_MU1022[14] = {
    DIO_NP(0x12410cu, DIO_SIG_PCM4_MU1101_NP_TRACK_PAYLOAD),
    DIO_NP(0x1240c4u, DIO_SIG_PCM4_MU1022_NP_TRACK_QUEUE),
    DIO_NP(0x12408cu, DIO_SIG_PCM4_MU1101_NP_PLAYBACK_PAYLOAD),
    DIO_NP(0x124044u, DIO_SIG_PCM4_MU1022_NP_PLAYBACK_QUEUE),
    DIO_NP(0x124014u, DIO_SIG_PCM4_MU1022_NP_ELAPSED),
    DIO_NP(0x124c80u, DIO_SIG_PCM4_MU1022_NP_TRACK_LAYOUT),
    DIO_NP(0x124bc4u, DIO_SIG_PCM4_MU1022_NP_PLAYBACK_LAYOUT),
    DIO_NP(0x1236c8u, DIO_SIG_PCM4_MU1394_NP_LISTENER_DROP),
    DIO_NP(0x15cae0u, DIO_SIG_PCM4_MU1022_NP_LISTENER_OWNER),
    DIO_NP(0x123900u, DIO_SIG_PCM4_MU1022_NP_LISTENER_RESOLVE),
    DIO_NP(0x123244u, DIO_SIG_PCM4_MU1101_NP_LISTENER_EXACT),
    DIO_NP(0x123a64u, DIO_SIG_PCM4_MU1022_NP_TARGET_0),
    DIO_NP(0x123ab0u, DIO_SIG_PCM4_MU1394_NP_TARGET_1),
    DIO_NP(0x123afcu, DIO_SIG_PCM4_MU1022_NP_TARGET_2),
};

/* MU1302 (seen on train P1302, a CN-market unit; 5.51.6 SR1) dio_manager b8d5468a:
 * the MU1101 code relinked, with its own CDIOManager vtable (0x1a65b0, data
 * +0x50). The manager, property, iface, geometry and location code sit at the
 * MU1101 addresses; the location dispatch moved +0x2184, the now-playing
 * cluster +0x3e80 (listener exact +0x3e84) and its layouts +0x1904. Arrays
 * below differ from MU1101 only in branch displacements, each checked to
 * reach the same function body or PLT import. */
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_INIT[] = {
    {0xe92d45f0u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe59f5360u, 0xffffffffu},
    {0xe24dd01cu, 0xffffffffu}, {0xe1a06001u, 0xffffffffu}, {0xe1a08002u, 0xffffffffu},
    {0xe08f5005u, 0xffffffffu}, {0xebfef12bu, 0xffffffffu}, {0xe584604cu, 0xffffffffu},
    {0xe59f3348u, 0xffffffffu}, {0xe3a00d16u, 0xffffffffu}, {0xe7957003u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe8060u, 0xffffffffu}, {0xe1a01008u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xebffa0c8u, 0xffffffffu}, {0xe3560000u, 0xffffffffu},
    {0xe5846038u, 0xffffffffu}, {0x0a00007bu, 0xffffffffu}, {0xe3a00070u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xebfe8057u, 0xffffffffu}, {0xe1a06000u, 0xffffffffu},
    {0xebffc85bu, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_SI_SVC_SETUP[] = {
    {0xe92d4ff0u, 0xffffffffu}, {0xe59f42a8u, 0xffffffffu}, {0xe59f52a8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe24dd0acu, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xe1d033f8u, 0xffffffffu}, {0xe3530002u, 0xffffffffu},
    {0xda000014u, 0xffffffffu}, {0xe3a0000fu, 0xffffffffu}, {0xebff1eb1u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_LOC_DISPATCH[] = {
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe5900008u, 0xffffffffu},
    {0xeb0001a2u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu},
    {0xe5903004u, 0xffffffffu}, {0xe284101cu, 0xffffffffu}, {0xe2800004u, 0xffffffffu},
    {0xe5933010u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu}, {0xe3a00000u, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_TRACK_PAYLOAD[] = {
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe5900018u, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xebfff963u, 0xffffffffu}, {0xe5940018u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}, {0xebfffc0eu, 0xffffffffu}, {0xe5840018u, 0xffffffffu},
    {0xe280001cu, 0xffffffffu}, {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_TRACK_QUEUE[] = {
    {0xe5903018u, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x15802018u, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea0033e7u, 0xffffffffu},
    {0xebfffc1bu, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_PLAYBACK_PAYLOAD[] = {
    {0xe92d4010u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe590001cu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000004u, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xebfff964u, 0xffffffffu}, {0xe594001cu, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe8bd8010u, 0xffffffffu}, {0xebfffc12u, 0xffffffffu}, {0xe584001cu, 0xffffffffu},
    {0xe280001cu, 0xffffffffu}, {0xe8bd8010u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_PLAYBACK_QUEUE[] = {
    {0xe590301cu, 0xffffffffu}, {0xe92d4010u, 0xffffffffu}, {0xe3530000u, 0xffffffffu},
    {0x13a02000u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0x1580201cu, 0xffffffffu},
    {0x0a000007u, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe1a00003u, 0xffffffffu}, {0xe3a01000u, 0xffffffffu}, {0xedc30b04u, 0xffffffffu},
    {0xe5832008u, 0xffffffffu}, {0xe8bd4010u, 0xffffffffu}, {0xea003407u, 0xffffffffu},
    {0xebfffc1fu, 0xffffffffu}, {0xe1a03000u, 0xffffffffu}, {0xeafffff4u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_ELAPSED[] = {
    {0xe92d4070u, 0xffffffffu}, {0xe1a04000u, 0xffffffffu}, {0xe1a05001u, 0xffffffffu},
    {0xebfffc1bu, 0xffffffffu}, {0xe5942008u, 0xffffffffu}, {0xedd40b04u, 0xffffffffu},
    {0xe3a01000u, 0xffffffffu}, {0xe580501cu, 0xffffffffu}, {0xedc00b04u, 0xffffffffu},
    {0xe5802008u, 0xffffffffu}, {0xe8bd4070u, 0xffffffffu}, {0xea003416u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_TRACK_LAYOUT[] = {
    {0xe3a03000u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu}, {0xe5843028u, 0xffffffffu},
    {0xe1a01007u, 0xffffffffu}, {0xe2846054u, 0xffffffffu}, {0xebffb15cu, 0xffffffffu},
    {0xe1a0000au, 0xffffffffu}, {0xe1a01007u, 0xffffffffu}, {0xe1a0500du, 0xffffffffu},
    {0xebffb1bbu, 0xffffffffu}, {0xe1a02008u, 0xffffffffu}, {0xe1a0300au, 0xffffffffu},
    {0xe28d8050u, 0xffffffffu}, {0xe1a0000du, 0xffffffffu}, {0xe1a01007u, 0xffffffffu},
    {0xebffb0fbu, 0xffffffffu}, {0xe28da060u, 0xffffffffu}, {0xe1a00008u, 0xffffffffu},
    {0xe1a01006u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_PLAYBACK_LAYOUT[] = {
    {0xe280500cu, 0xffffffffu}, {0xe28d6010u, 0xffffffffu}, {0xe3a02000u, 0xffffffffu},
    {0xe1a01005u, 0xffffffffu}, {0xe5802008u, 0xffffffffu}, {0xe5832000u, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe5832004u, 0xffffffffu}, {0xe28d4020u, 0xffffffffu},
    {0xebffb187u, 0xffffffffu}, {0xe1a00004u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_LISTENER_DROP[] = {
    {0xe5902008u, 0xffffffffu}, {0xe590300cu, 0xffffffffu}, {0xe92d41f0u, 0xffffffffu},
    {0xe1923003u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_LISTENER_OWNER[] = {
    {0xe2840008u, 0xffffffffu}, {0xebff2b0bu, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_LISTENER_RESOLVE[] = {
    {0xe92d4070u, 0xffffffffu}, {0xed2d8b02u, 0xffffffffu}, {0xe59f4050u, 0xffffffffu},
    {0xec410b18u, 0xffffffffu}, {0xe59f504cu, 0xffffffffu}, {0xe08f4004u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebffacf0u, 0xffffffffu}, {0xe3500000u, 0xffffffffu},
    {0x0a000000u, 0xffffffffu}, {0xebffaf51u, 0xffffffffu}, {0xe59f3034u, 0xffffffffu},
    {0xec510b18u, 0xffffffffu}, {0xe7942003u, 0xffffffffu}, {0xeb002d5fu, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebffaeaeu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebffacfbu, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xecbd8b02u, 0xffffffffu}, {0xe8bd8070u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_LISTENER_EXACT[] = {
    {0xeb000205u, 0xffffffffu}, {0xe3500000u, 0xffffffffu}, {0x0afffff9u, 0xffffffffu},
    {0xe590301cu, 0xffffffffu}, {0xe285101cu, 0xffffffffu}, {0xe280001cu, 0xffffffffu},
    {0xe5933018u, 0xffffffffu}, {0xe12fff33u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_TARGET_0[] = {
    {0xe92d47f0u, 0xffffffffu}, {0xe59f40c8u, 0xffffffffu}, {0xe59f50c8u, 0xffffffffu},
    {0xe1a06000u, 0xffffffffu}, {0xe08f4004u, 0xffffffffu}, {0xe1a07001u, 0xffffffffu},
    {0xe7940005u, 0xffffffffu}, {0xebffac97u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_TARGET_1[] = {
    {0xe30f9fffu, 0xffffffffu}, {0xe0077009u, 0xffffffffu}, {0xe59c2000u, 0xffffffffu},
    {0xe5923000u, 0xffffffffu}, {0xe1530006u, 0xffffffffu}, {0x0a000014u, 0xffffffffu},
    {0xe3a03000u, 0xffffffffu}, {0xe2833001u, 0xffffffffu}, {0xe1530000u, 0xffffffffu},
};
static const struct dio_arm_word DIO_SIG_PCM4_MU1302_NP_TARGET_2[] = {
    {0xe5926008u, 0xffffffffu}, {0xe7940005u, 0xffffffffu}, {0xebffae3eu, 0xffffffffu},
    {0xe3500000u, 0xffffffffu}, {0x0a000000u, 0xffffffffu}, {0xebffac8bu, 0xffffffffu},
    {0xe1a00006u, 0xffffffffu}, {0xe8bd87f0u, 0xffffffffu}, {0xe5923004u, 0xffffffffu},
};
static const struct dio_np_sig DIO_NP_MU1302[14] = {
    DIO_NP(0x127f94u, DIO_SIG_PCM4_MU1302_NP_TRACK_PAYLOAD),
    DIO_NP(0x127f4cu, DIO_SIG_PCM4_MU1302_NP_TRACK_QUEUE),
    DIO_NP(0x127f14u, DIO_SIG_PCM4_MU1302_NP_PLAYBACK_PAYLOAD),
    DIO_NP(0x127eccu, DIO_SIG_PCM4_MU1302_NP_PLAYBACK_QUEUE),
    DIO_NP(0x127e9cu, DIO_SIG_PCM4_MU1302_NP_ELAPSED),
    DIO_NP(0x12658cu, DIO_SIG_PCM4_MU1302_NP_TRACK_LAYOUT),
    DIO_NP(0x1264d0u, DIO_SIG_PCM4_MU1302_NP_PLAYBACK_LAYOUT),
    DIO_NP(0x127550u, DIO_SIG_PCM4_MU1302_NP_LISTENER_DROP),
    DIO_NP(0x15caf8u, DIO_SIG_PCM4_MU1302_NP_LISTENER_OWNER),
    DIO_NP(0x127788u, DIO_SIG_PCM4_MU1302_NP_LISTENER_RESOLVE),
    DIO_NP(0x1270d0u, DIO_SIG_PCM4_MU1302_NP_LISTENER_EXACT),
    DIO_NP(0x1278ecu, DIO_SIG_PCM4_MU1302_NP_TARGET_0),
    DIO_NP(0x127938u, DIO_SIG_PCM4_MU1302_NP_TARGET_1),
    DIO_NP(0x127984u, DIO_SIG_PCM4_MU1302_NP_TARGET_2),
};

static int dio_np_row_matches(const uint8_t *rx_mem, uint32_t rx_va, uint32_t rx_size,
                              const struct dio_np_sig *row)
{
    size_t i;
    for (i = 0; i < 14u; ++i)
        if (!dio_match_at(rx_mem, rx_va, rx_size, row[i].at, row[i].sig, row[i].len)) return 0;
    return 1;
}

int dio_symbols_resolve_from(const uint8_t *rx_mem, uint32_t rx_va, uint32_t rx_size,
                                   const uint8_t *rw_mem, uint32_t rw_va, uint32_t rw_size,
                                   dio_sym_lookup_fn lookup, void *lookup_ctx,
                                   struct dio_symbols *out)
{
    static const uint8_t iface_literal[22] = {
        0x56, 0x07, 0x01, 0x00, 0xff, 0xff, 0xff, 0x7f,
        'i', 'n', 't', 'e', 'r', 'f', 'a', 'c', 'e', 'N', 'a', 'm', 'e', 0x00
    };
    uint32_t vtv_mgr, vtv_csi, vtv_iap;
    uint32_t insn, target;
    uint32_t worker_hits[4];
    size_t worker_count;
    size_t i;
    uint32_t reg_call_site, reg_fn;
    unsigned thunk_hits;

    if (!rx_mem || !rw_mem || !lookup || !out) return 0;
    memset(out, 0, sizeof(*out));

    /* Group A: CDIOManager vptr, dtor, and CDIOController::init allocation sites */
    out->fail_stage = 1;
    vtv_mgr = lookup("_ZTVN3dio11CDIOManagerE", lookup_ctx);
    if (!vtv_mgr) return 0;
    /* MU0816 is the MU0815 code relinked: every CN behaviour
     * (manager size 0x310, CN location callback, SI binding) applies. */
    const int mu0816 = vtv_mgr == 0x1a49e0u;
    /* MU0818 is the MU0815 code rebuilt with a larger manager (0x568). */
    const int mu0818 = vtv_mgr == 0x1a4558u;
    const int cn_mu0815 = vtv_mgr == 0x1a4858u || mu0816 || mu0818;
    /* MU1302 (b8d5468a): MU1101 code relinked, own vtable (data +0x50). */
    const int mu1302 = vtv_mgr == 0x1a65b0u;
    const int er_mu1394 = vtv_mgr == 0x1a6560u || mu1302;
    const int pcm4 = cn_mu0815 || er_mu1394 || vtv_mgr == 0x1a65d8u;
    /* MU1022 (5b2814bc): MU1394 vtable, MU1101 code at the MU1476 addresses. */
    const int mu1022 = vtv_mgr == 0x1a6560u && dio_match_at(rx_mem, rx_va, rx_size, 0x172b9cu, DIO_SIG_PCM4_MU1022_INIT,
                                                 DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1022_INIT));
    const int er_at = er_mu1394 && !mu1022;
    out->cn_family = cn_mu0815;
    out->dio_manager_vptr = vtv_mgr + 8u;
    if (!dio_read_u32(rw_mem, rw_va, rw_size, out->dio_manager_vptr, &out->dio_manager_dtor)) return 0;
    if (!dio_read_u32(rx_mem, rx_va, rx_size, out->dio_manager_dtor, &insn)) return 0;

    out->fail_stage = 2;
    if (dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_INIT_FN, DIO_ARRAY_LEN(DIO_SIG_INIT_FN), &out->init_fn)) {
        out->manager_new_size = 0x2f0u;
        out->manager_new_return = out->init_fn + 0x38u;
        out->next_new_return = out->init_fn + 0x5cu;
    } else if (mu0818) {
        if (!dio_match_at(rx_mem, rx_va, rx_size, 0x17246cu, DIO_SIG_PCM4_MU0818_INIT,
                          DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0818_INIT))) return 0;
        out->init_fn = 0x17246cu;
        out->manager_new_size = 0x568u;
        out->manager_new_return = 0x1724a4u;
        out->next_new_return = 0x1724c8u;
    } else if (cn_mu0815) {
        if (!dio_match_at(rx_mem, rx_va, rx_size, 0x172884u, mu0816 ? DIO_SIG_PCM4_MU0816_INIT : DIO_SIG_PCM4_MU0815_INIT,
                          mu0816 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0816_INIT) : DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_INIT))) return 0;
        out->init_fn = 0x172884u;
        out->manager_new_size = 0x310u;
        out->manager_new_return = 0x1728bcu;
        out->next_new_return = 0x1728e0u;
    } else if (mu1022) {
        out->init_fn = 0x172b9cu;
        out->manager_new_size = 0x580u;
        out->manager_new_return = 0x172bd4u;
        out->next_new_return = 0x172bf8u;
    } else if (mu1302) {
        if (!dio_match_at(rx_mem, rx_va, rx_size, 0x172bb4u, DIO_SIG_PCM4_MU1302_INIT,
                          DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1302_INIT))) return 0;
        out->init_fn = 0x172bb4u;
        out->manager_new_size = 0x580u;
        out->manager_new_return = 0x172becu;
        out->next_new_return = 0x172c10u;
    } else if (er_mu1394) {
        if (!dio_match_at(rx_mem, rx_va, rx_size, 0x172bb4u, DIO_SIG_PCM4_MU1394_INIT,
                          DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1394_INIT))) return 0;
        out->init_fn = 0x172bb4u;
        out->manager_new_size = 0x580u;
        out->manager_new_return = 0x172becu;
        out->next_new_return = 0x172c10u;
    } else {
        if (vtv_mgr != 0x1a65d8u ||
            !dio_match_at(rx_mem, rx_va, rx_size, 0x172b9cu, DIO_SIG_PCM4_MU1476_INIT,
                          DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_INIT)))
            return 0;
        out->init_fn = 0x172b9cu;
        out->manager_new_size = 0x580u;
        out->manager_new_return = 0x172bd4u;
        out->next_new_return = 0x172bf8u;
    }
    out->next_new_size = 0x70u;

    /* Group B: managed mDNS kill callsite */
    out->fail_stage = 3;
    if (!dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_KILL_STOP, DIO_ARRAY_LEN(DIO_SIG_KILL_STOP), &out->kill_stop_call))
        return 0;
    out->kill_caller = out->kill_stop_call + 0x14u;

    /* Group C: interfaceName carplay0 -> uap0 callsite & rodata CFLString */
    out->fail_stage = 4;
    if (pcm4) {
        if (mu0818 ? !dio_match_at(rx_mem, rx_va, rx_size, 0x15d95cu, DIO_SIG_PCM4_MU0818_IFACE, DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0818_IFACE)) :
            !dio_match_at(rx_mem, rx_va, rx_size, (cn_mu0815 ? 0x15ddd0u : er_at ? 0x15d39cu : 0x15d384u), (cn_mu0815 ? DIO_SIG_PCM4_MU0815_IFACE : mu1022 ? DIO_SIG_PCM4_MU1022_IFACE : er_mu1394 ? DIO_SIG_PCM4_MU1394_IFACE : DIO_SIG_PCM4_MU1476_IFACE),
                          (cn_mu0815 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_IFACE) : er_mu1394 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1394_IFACE) : DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_IFACE))))
            return 0;
        out->iface_set_site = (mu0818 ? 0x15d984u : cn_mu0815 ? 0x15ddf8u : er_at ? 0x15d3c4u : 0x15d3acu);
        out->iface_caller = (mu0818 ? 0x15d99cu : cn_mu0815 ? 0x15de10u : er_at ? 0x15d3dcu : 0x15d3c4u);
    } else {
        if (!dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_IFACE_SET, DIO_ARRAY_LEN(DIO_SIG_IFACE_SET), &out->iface_set_site))
            return 0;
        out->iface_caller = out->iface_set_site + 0x18u;
    }
    if (!dio_scan_unique_bytes(rx_mem, rx_va, rx_size, iface_literal, sizeof(iface_literal), &out->iface_prop))
        return 0;
    if (pcm4 && out->iface_prop != (mu0818 ? 0x19721cu : mu0816 ? 0x197734u : cn_mu0815 ? 0x1975a8u : mu1022 ? 0x198b20u : mu1302 ? 0x198b74u : er_mu1394 ? 0x198b24u : 0x198ab8u))
        return 0;

    /* Group D: display dimensions, StartAirPlay, StopAirPlay */
    out->fail_stage = 5;
    if (!dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_DISPLAY_DIMS, DIO_ARRAY_LEN(DIO_SIG_DISPLAY_DIMS), &out->display_dims_fn))
        return 0;
    if (!dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_START_AIRPLAY, DIO_ARRAY_LEN(DIO_SIG_START_AIRPLAY), &out->start_airplay_fn))
        return 0;
    if (pcm4) {
        if (!dio_match_at(rx_mem, rx_va, rx_size, (mu0818 ? 0x155fb4u : cn_mu0815 ? 0x15641cu : er_at ? 0x1554f8u : 0x1554e0u), (cn_mu0815 ? DIO_SIG_PCM4_MU0815_STOP : er_mu1394 ? DIO_SIG_PCM4_MU1394_STOP : DIO_SIG_PCM4_MU1476_STOP),
                          (cn_mu0815 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_STOP) : er_mu1394 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1394_STOP) : DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_STOP))) ||
            !dio_match_at(rx_mem, rx_va, rx_size, (mu0818 ? 0x16b0b4u : cn_mu0815 ? 0x16b518u : er_at ? 0x16b7bcu : 0x16b7a4u), (cn_mu0815 ? DIO_SIG_PCM4_MU0815_GEOMETRY : er_mu1394 ? DIO_SIG_PCM4_MU1394_GEOMETRY : DIO_SIG_PCM4_MU1476_GEOMETRY),
                          (cn_mu0815 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_GEOMETRY) : er_mu1394 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1394_GEOMETRY) : DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_GEOMETRY))))
            return 0;
        out->stop_airplay_fn = (mu0818 ? 0x155fb4u : cn_mu0815 ? 0x15641cu : er_at ? 0x1554f8u : 0x1554e0u);
        out->airplay_thread_offset = 0x1b0u;
        out->display_geometry_offset = 0x268u;
    } else {
        if (!dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_STOP_AIRPLAY,
                             DIO_ARRAY_LEN(DIO_SIG_STOP_AIRPLAY), &out->stop_airplay_fn))
            return 0;
        out->airplay_thread_offset = 0x168u;
        out->display_geometry_offset = 0x224u;
    }

    /* Group E: copy-property handoff callbacks, wait/signal chain, and dtor release */
    out->fail_stage = 6;
    out->delegate_slot3 = lookup("_ZN3dio11CDIOManager28s_serverCopyPropertyCallbackEP28AirPlayReceiverServerPrivateP9CFLStringPKvPiPv", lookup_ctx);
    out->delegate_slot5 = lookup("_ZN3dio11CDIOManager24s_sessionCreatedCallbackEP28AirPlayReceiverServerPrivateP29AirPlayReceiverSessionPrivatePv", lookup_ctx);
    out->delegate_slot6 = lookup("_ZN3dio11CDIOManager31s_sessionCreationFailedCallbackEP28AirPlayReceiverServerPrivateiPv", lookup_ctx);
    if (!out->delegate_slot3 || !out->delegate_slot5 || !out->delegate_slot6) return 0;
    if (!dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_SET_DELEGATE, DIO_ARRAY_LEN(DIO_SIG_SET_DELEGATE), &out->set_delegate_call))
        return 0;
    out->set_delegate_caller = out->set_delegate_call + 0x18u;

    out->fail_stage = 7;
    out->prop_post_wait = out->delegate_slot3 + 0x5cu;
    if (!dio_match_at(rx_mem, rx_va, rx_size, out->prop_post_wait, DIO_SIG_PROP_POST_WAIT, DIO_ARRAY_LEN(DIO_SIG_PROP_POST_WAIT)))
        return 0;
    if (!dio_read_u32(rx_mem, rx_va, rx_size, out->prop_post_wait + 12u, &insn) ||
        !dio_decode_branch(out->prop_post_wait + 12u, insn, &out->prop_wait_wrapper))
        return 0;
    if (pcm4) {
        if (!dio_match_at(rx_mem, rx_va, rx_size, out->prop_wait_wrapper, (mu0818 ? DIO_SIG_PCM4_MU0818_WAIT_WRAP : cn_mu0815 ? DIO_SIG_PCM4_MU0815_WAIT_WRAP : er_mu1394 ? DIO_SIG_PCM4_MU1394_WAIT_WRAP : DIO_SIG_PCM4_MU1476_WAIT_WRAP),
                          (mu0818 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0818_WAIT_WRAP) : cn_mu0815 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_WAIT_WRAP) : er_mu1394 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1394_WAIT_WRAP) : DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_WAIT_WRAP))))
            return 0;
    } else if (!dio_match_at(rx_mem, rx_va, rx_size, out->prop_wait_wrapper, DIO_SIG_PROP_WAIT_WRAP,
                             DIO_ARRAY_LEN(DIO_SIG_PROP_WAIT_WRAP))) {
        return 0;
    }
    if (!dio_read_u32(rx_mem, rx_va, rx_size, out->prop_wait_wrapper + 8u, &insn) ||
        !dio_decode_branch(out->prop_wait_wrapper + 8u, insn, &out->prop_wait_entry))
        return 0;
    if (!dio_match_at(rx_mem, rx_va, rx_size, out->prop_wait_entry, DIO_SIG_PROP_WAIT_ENT, DIO_ARRAY_LEN(DIO_SIG_PROP_WAIT_ENT)))
        return 0;

    out->fail_stage = 8;
    if (mu0818) {
        if (!dio_match_at(rx_mem, rx_va, rx_size, 0x1591f8u, DIO_SIG_PCM4_MU0818_PROP_WORKER_A, DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0818_PROP_WORKER_A)) ||
            !dio_match_at(rx_mem, rx_va, rx_size, 0x160facu, DIO_SIG_PCM4_MU0818_PROP_WORKER_B, DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0818_PROP_WORKER_B)) ||
            out->dio_manager_dtor != 0x15bd04u ||
            !dio_match_at(rx_mem, rx_va, rx_size, 0x15be78u, DIO_SIG_PCM4_MU0818_PROP_DTOR_REL, DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0818_PROP_DTOR_REL)))
            return 0;
        out->prop_signal_entry = 0x176c24u;
        out->prop_copy_helper = 0x1590c8u;
        out->prop_worker_result = 0x159230u;
        out->prop_dtor_release = 0x15be78u;
        out->prop_mutex_offset = 0x1e8u;
        out->prop_ready_offset = 0x1d9u;
        out->prop_value_offset = 0x234u;
    } else if (pcm4) {
        if (!dio_match_at(rx_mem, rx_va, rx_size, (cn_mu0815 ? 0x159678u : er_at ? 0x158780u : 0x158768u), (cn_mu0815 ? DIO_SIG_PCM4_MU0815_PROP_WORKER_A : er_mu1394 ? DIO_SIG_PCM4_MU1394_PROP_WORKER_A : DIO_SIG_PCM4_MU1476_PROP_WORKER_A),
                          (cn_mu0815 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_PROP_WORKER_A) : er_mu1394 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1394_PROP_WORKER_A) : DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_PROP_WORKER_A))) ||
            !dio_match_at(rx_mem, rx_va, rx_size, (cn_mu0815 ? 0x161420u : er_at ? 0x161734u : 0x16171cu), (cn_mu0815 ? DIO_SIG_PCM4_MU0815_PROP_WORKER_B : er_mu1394 ? DIO_SIG_PCM4_MU1394_PROP_WORKER_B : DIO_SIG_PCM4_MU1476_PROP_WORKER_B),
                          (cn_mu0815 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_PROP_WORKER_B) : er_mu1394 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1394_PROP_WORKER_B) : DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_PROP_WORKER_B))) ||
            out->dio_manager_dtor != (cn_mu0815 ? 0x15c174u : er_at ? 0x15c728u : 0x15c710u) ||
            !dio_match_at(rx_mem, rx_va, rx_size, (cn_mu0815 ? 0x15c2e8u : er_at ? 0x15c89cu : 0x15c884u), (cn_mu0815 ? DIO_SIG_PCM4_MU0815_PROP_DTOR_REL : mu1022 ? DIO_SIG_PCM4_MU1022_PROP_DTOR_REL : er_mu1394 ? DIO_SIG_PCM4_MU1394_PROP_DTOR_REL : DIO_SIG_PCM4_MU1476_PROP_DTOR_REL),
                          (cn_mu0815 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_PROP_DTOR_REL) : er_mu1394 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1394_PROP_DTOR_REL) : DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_PROP_DTOR_REL))))
            return 0;
        out->prop_signal_entry = (cn_mu0815 ? 0x1770b4u : er_at ? 0x177444u : 0x17742cu);
        out->prop_copy_helper = (cn_mu0815 ? 0x159548u : er_at ? 0x158650u : 0x158638u);
        out->prop_worker_result = (cn_mu0815 ? 0x1596b0u : er_at ? 0x1587a0u : 0x158788u);
        out->prop_dtor_release = (cn_mu0815 ? 0x15c2e8u : er_at ? 0x15c89cu : 0x15c884u);
        out->prop_mutex_offset = 0x1e8u;
        out->prop_ready_offset = 0x1d9u;
        out->prop_value_offset = 0x234u;
    } else {
        worker_count = dio_scan_sig(rx_mem, rx_va, rx_size, DIO_SIG_PROP_WORKER, DIO_ARRAY_LEN(DIO_SIG_PROP_WORKER),
                                    worker_hits, DIO_ARRAY_LEN(worker_hits));
        if (worker_count < 1u || worker_count > 2u) return 0;
        for (i = 0; i < worker_count; ++i) {
            uint32_t sig_va = 0, helper_va = 0;
            if (!dio_read_u32(rx_mem, rx_va, rx_size, worker_hits[i] + 0x34u, &insn) ||
                !dio_decode_branch(worker_hits[i] + 0x34u, insn, &sig_va))
                return 0;
            if (!dio_read_u32(rx_mem, rx_va, rx_size, worker_hits[i] + 0x20u, &insn) ||
                !dio_decode_branch(worker_hits[i] + 0x20u, insn, &helper_va))
                return 0;
            if (i == 0) {
                out->prop_signal_entry = sig_va;
                out->prop_copy_helper = helper_va;
                out->prop_worker_result = worker_hits[i] + 0x0cu;
            } else if (sig_va != out->prop_signal_entry) {
                return 0;
            }
        }
        out->prop_dtor_release = out->dio_manager_dtor + 0x184u;
        if (!dio_match_at(rx_mem, rx_va, rx_size, out->prop_dtor_release, DIO_SIG_PROP_DTOR_REL, DIO_ARRAY_LEN(DIO_SIG_PROP_DTOR_REL)))
            return 0;
        out->prop_mutex_offset = 0x1a0u;
        out->prop_ready_offset = 0x191u;
        out->prop_value_offset = 0x1f0u;
    }
    if (!dio_match_at(rx_mem, rx_va, rx_size, out->prop_signal_entry, DIO_SIG_PROP_SIGNAL,
                      DIO_ARRAY_LEN(DIO_SIG_PROP_SIGNAL)))
        return 0;

    /* Group F: CSIService vtable, notify thunk (sub r0, r0, #44; b notify), state helper, SharedPtr::operator= */
    out->fail_stage = 9;
    vtv_csi = lookup("_ZTVN3dio10CSIServiceE", lookup_ctx);
    if (!vtv_csi) return 0;
    out->si_svc_vtable = vtv_csi + 8u;
    if (!dio_read_u32(rw_mem, rw_va, rw_size, out->si_svc_vtable + 0u, &out->si_svc_init_fn) ||
        !dio_read_u32(rw_mem, rw_va, rw_size, out->si_svc_vtable + 4u, &out->si_svc_setup_fn) ||
        !dio_read_u32(rw_mem, rw_va, rw_size, out->si_svc_vtable + 14u * 4u, &out->si_svc_notify_fn))
        return 0;
    if (!dio_match_at(rx_mem, rx_va, rx_size, out->si_svc_init_fn, DIO_SIG_SI_SVC_INIT, DIO_ARRAY_LEN(DIO_SIG_SI_SVC_INIT)))
        return 0;
    if (pcm4) {
        if (!dio_match_at(rx_mem, rx_va, rx_size, out->si_svc_setup_fn, (mu0818 ? DIO_SIG_PCM4_MU0818_SI_SVC_SETUP : mu0816 ? DIO_SIG_PCM4_MU0816_SI_SVC_SETUP : cn_mu0815 ? DIO_SIG_PCM4_MU0815_SI_SVC_SETUP : mu1022 ? DIO_SIG_PCM4_MU1022_SI_SVC_SETUP : mu1302 ? DIO_SIG_PCM4_MU1302_SI_SVC_SETUP : er_mu1394 ? DIO_SIG_PCM4_MU1394_SI_SVC_SETUP : DIO_SIG_PCM4_MU1476_SI_SVC_SETUP),
                          (mu0818 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0818_SI_SVC_SETUP) : mu0816 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0816_SI_SVC_SETUP) : cn_mu0815 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_SI_SVC_SETUP) : er_mu1394 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1394_SI_SVC_SETUP) : DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_SI_SVC_SETUP))))
            return 0;
    } else if (!dio_match_at(rx_mem, rx_va, rx_size, out->si_svc_setup_fn, DIO_SIG_SI_SVC_SETUP,
                             DIO_ARRAY_LEN(DIO_SIG_SI_SVC_SETUP))) {
        return 0;
    }
    thunk_hits = 0;
    for (i = 15u; i < 36u; ++i) {
        uint32_t slot_va = out->si_svc_vtable + (uint32_t)(i * 4u);
        uint32_t fn_va = 0, w0 = 0, w1 = 0;
        if (!dio_read_u32(rw_mem, rw_va, rw_size, slot_va, &fn_va)) break;
        if (dio_read_u32(rx_mem, rx_va, rx_size, fn_va, &w0) && w0 == 0xe240002cu &&
            dio_read_u32(rx_mem, rx_va, rx_size, fn_va + 4u, &w1) &&
            dio_decode_branch(fn_va + 4u, w1, &target) && target == out->si_svc_notify_fn) {
            out->si_svc_notify_slot = slot_va;
            out->si_svc_notify_thunk = fn_va;
            ++thunk_hits;
        }
    }
    if (thunk_hits != 1u) return 0;
    if (!dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_SI_SVC_STATE, DIO_ARRAY_LEN(DIO_SIG_SI_SVC_STATE), &out->si_svc_state_fn))
        return 0;
    out->sharedptr_assign = lookup("_ZN4util20SharedPtrDefaultBaseaSERKS0_", lookup_ctx);
    if (!out->sharedptr_assign) return 0;

    /* Group G: native vehicle NMEA slots and secondary thunks. */
    out->fail_stage = 10;
    if (pcm4) {
        uint32_t job_table = lookup("_ZTVN3dio27CIAP2ServiceJob_SendGPSDataE", lookup_ctx);
        uint32_t dispatch;
        uint32_t secondary_base;

        vtv_iap = lookup("_ZTVN3dio15CIpodAP2ServiceE", lookup_ctx);
        if (!vtv_iap || !job_table ||
            !dio_read_u32(rw_mem, rw_va, rw_size, job_table + 0x10u, &dispatch) ||
            !dio_match_at(rx_mem, rx_va, rx_size, dispatch, (mu0818 ? DIO_SIG_PCM4_MU0818_LOC_DISPATCH : mu0816 ? DIO_SIG_PCM4_MU0816_LOC_DISPATCH : cn_mu0815 ? DIO_SIG_PCM4_MU0815_LOC_DISPATCH : mu1302 ? DIO_SIG_PCM4_MU1302_LOC_DISPATCH : er_mu1394 ? DIO_SIG_PCM4_MU1394_LOC_DISPATCH : DIO_SIG_PCM4_MU1476_LOC_DISPATCH),
                          (mu0818 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0818_LOC_DISPATCH) : mu0816 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0816_LOC_DISPATCH) : cn_mu0815 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_LOC_DISPATCH) : mu1302 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1302_LOC_DISPATCH) : er_mu1394 ? DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1394_LOC_DISPATCH) : DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_LOC_DISPATCH))) ||
            !dio_read_u32(rw_mem, rw_va, rw_size, vtv_iap + (cn_mu0815 ? 0x20u : er_mu1394 ? 0x24u : 0x24u), &secondary_base) ||
            secondary_base != 0xfffffffcu)
            return 0;
        out->si_loc_primary_slot = vtv_iap + 0x1cu;
        out->si_loc_secondary_slot = vtv_iap + (cn_mu0815 ? 0x30u : er_mu1394 ? 0x3cu : 0x3cu);
        if (!dio_read_u32(rw_mem, rw_va, rw_size, out->si_loc_primary_slot, &out->si_loc_primary_fn) ||
            !dio_read_u32(rw_mem, rw_va, rw_size, out->si_loc_secondary_slot, &out->si_loc_secondary_fn) ||
            !dio_read_u32(rx_mem, rx_va, rx_size, out->si_loc_secondary_fn, &insn) ||
            insn != 0xe2400004u ||
            !dio_read_u32(rx_mem, rx_va, rx_size, out->si_loc_secondary_fn + 4u, &insn) ||
            !dio_decode_branch(out->si_loc_secondary_fn + 4u, insn, &target) ||
            target != out->si_loc_primary_fn) return 0;
        if (cn_mu0815) {
            if (!dio_match_at(rx_mem, rx_va, rx_size, target, DIO_SIG_PCM4_MU0815_LOCATION_CALLBACK,
                              DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_LOCATION_CALLBACK)) ||
                (mu0818 ? !dio_match_at(rx_mem, rx_va, rx_size, 0x179108u, DIO_SIG_PCM4_MU0818_LOCATION_STRING,
                                        DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0818_LOCATION_STRING)) :
                 !dio_match_at(rx_mem, rx_va, rx_size, 0x179598u, DIO_SIG_PCM4_MU0815_LOCATION_STRING,
                               DIO_ARRAY_LEN(DIO_SIG_PCM4_MU0815_LOCATION_STRING)))) return 0;
        } else if (!dio_match_at(rx_mem, rx_va, rx_size, target + 0xb0u,
                          er_mu1394 ? DIO_SIG_PCM4_MU1394_LOC_VECTOR : DIO_SIG_PCM4_MU1476_LOC_VECTOR,
                          DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_LOC_VECTOR)) ||
            !dio_match_at(rx_mem, rx_va, rx_size, target + 0x16cu,
                          er_mu1394 ? DIO_SIG_PCM4_MU1394_LOC_VECTOR_TAIL : DIO_SIG_PCM4_MU1476_LOC_VECTOR_TAIL,
                          DIO_ARRAY_LEN(DIO_SIG_PCM4_MU1476_LOC_VECTOR_TAIL)))
            return 0;
    } else {
        vtv_iap = lookup("_ZTVN3dio18CIAP2ServiceCinemoE", lookup_ctx);
        if (!vtv_iap) return 0;
        out->si_loc_primary_slot = vtv_iap + 0x1cu;
        if (!dio_read_u32(rw_mem, rw_va, rw_size, out->si_loc_primary_slot, &out->si_loc_primary_fn)) return 0;
        if (!dio_match_at(rx_mem, rx_va, rx_size, out->si_loc_primary_fn, DIO_SIG_SI_LOC_FN, DIO_ARRAY_LEN(DIO_SIG_SI_LOC_FN)))
            return 0;
        thunk_hits = 0;
        for (i = 0x20u; i < 0x150u; i += 4u) {
            uint32_t slot_va = vtv_iap + (uint32_t)i;
            uint32_t fn_va = 0, w0 = 0, w1 = 0;
            if (!dio_read_u32(rw_mem, rw_va, rw_size, slot_va, &fn_va)) break;
            if (dio_read_u32(rx_mem, rx_va, rx_size, fn_va, &w0) && w0 == 0xe2400004u &&
                dio_read_u32(rx_mem, rx_va, rx_size, fn_va + 4u, &w1) &&
                dio_decode_branch(fn_va + 4u, w1, &target) && target == out->si_loc_primary_fn) {
                out->si_loc_secondary_slot = slot_va;
                out->si_loc_secondary_fn = fn_va;
                ++thunk_hits;
            }
        }
        if (thunk_hits != 1u) return 0;
    }

    /* Group H: exact MU1476 queue and listener layout. */
    if (pcm4) {
        const struct dio_np_sig *row = cn_mu0815 ? (mu0818 ? DIO_NP_MU0818 : mu0816 ? DIO_NP_MU0816 : DIO_NP_MU0815)
                                     : mu1022 ? DIO_NP_MU1022 : mu1302 ? DIO_NP_MU1302 : er_mu1394 ? DIO_NP_MU1394 : DIO_NP_MU1476;
        out->fail_stage = 11;
        if (!dio_np_row_matches(rx_mem, rx_va, rx_size, row)) {
            if (row != DIO_NP_MU1394 || !dio_np_row_matches(rx_mem, rx_va, rx_size, DIO_NP_MU1101)) return 0;
            row = DIO_NP_MU1101;
        }
        out->np_track_payload = row[0].at;
        out->np_track = row[1].at;
        out->np_playback_payload = row[2].at;
        out->np_playback = row[3].at;
        out->np_elapsed = row[4].at;
        out->np_resolve_listener = row[11].at;
        dio_resolve_telephony(rx_mem, rx_va, rx_size, out->np_elapsed, out->np_track, out);
    } else {
        out->fail_stage = 11;
        if (!dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_NP_TRACK, DIO_ARRAY_LEN(DIO_SIG_NP_TRACK), &out->np_track))
            return 0;
        if (!dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_NP_PLAYBACK, DIO_ARRAY_LEN(DIO_SIG_NP_PLAYBACK), &out->np_playback))
            return 0;
        if (out->np_playback < rx_va + 0x30u) return 0;
        out->np_elapsed = out->np_playback - 0x30u;
        if (!dio_match_at(rx_mem, rx_va, rx_size, out->np_elapsed, DIO_SIG_NP_ELAPSED, DIO_ARRAY_LEN(DIO_SIG_NP_ELAPSED)))
            return 0;

        out->fail_stage = 12;
        if (!dio_scan_unique(rx_mem, rx_va, rx_size, DIO_SIG_NP_REG_CALL, DIO_ARRAY_LEN(DIO_SIG_NP_REG_CALL), &reg_call_site))
            return 0;
        if (!dio_read_u32(rx_mem, rx_va, rx_size, reg_call_site + 16u, &insn) ||
            !dio_decode_branch(reg_call_site + 16u, insn, &reg_fn))
            return 0;
        if (reg_fn < rx_va + 0xe0u) return 0;
        out->np_resolve_listener = reg_fn - 0xe0u;
        if (!dio_match_at(rx_mem, rx_va, rx_size, out->np_resolve_listener, DIO_SIG_NP_RESOLVE, DIO_ARRAY_LEN(DIO_SIG_NP_RESOLVE)))
            return 0;

    }

    out->fail_stage = 0;
    out->valid = 1;
    return 1;
}

static struct dio_symbols g_dio_symbols;
static pthread_once_t g_dio_symbols_once = PTHREAD_ONCE_INIT;

static uint32_t dio_live_dlsym(const char *name, void *ctx)
{
    void *sym;
    (void)ctx;
    sym = dlsym(RTLD_DEFAULT, name);
    return (uint32_t)(uintptr_t)sym;
}

static void dio_symbols_init_once(void)
{
    const uint8_t *base;
    uint32_t e_phoff;
    uint16_t e_type, e_machine, e_phentsize, e_phnum, i;
    uint32_t rx_va = 0, rx_size = 0;
    uint32_t rw_va = 0, rw_size = 0;
    char msg[128];
    int len;

    if (sizeof(void *) != 4u) return;
    base = (const uint8_t *)(uintptr_t)0x00100000u;
    if (memcmp(base, "\x7f" "ELF", 4u) != 0 || base[4] != 1u || base[5] != 1u) return;
    memcpy(&e_type, base + 16u, 2u);
    memcpy(&e_machine, base + 18u, 2u);
    memcpy(&e_phoff, base + 28u, 4u);
    memcpy(&e_phentsize, base + 42u, 2u);
    memcpy(&e_phnum, base + 44u, 2u);
    if (e_type != 2u || e_machine != 40u || e_phentsize != 32u ||
        e_phnum < 2u || e_phnum > 16u || e_phoff > 0x1000u) return;

    for (i = 0; i < e_phnum; ++i) {
        const uint8_t *ph = base + e_phoff + (uint32_t)i * 32u;
        uint32_t p_type, p_vaddr, p_filesz, p_flags;
        memcpy(&p_type, ph + 0u, 4u);
        memcpy(&p_vaddr, ph + 8u, 4u);
        memcpy(&p_filesz, ph + 16u, 4u);
        memcpy(&p_flags, ph + 24u, 4u);
        if (p_type != 1u || p_filesz == 0u) continue;
        if ((p_flags & 1u) != 0u && rx_size == 0u) {
            rx_va = p_vaddr;
            rx_size = p_filesz;
        } else if ((p_flags & 2u) != 0u && rw_size == 0u) {
            rw_va = p_vaddr;
            rw_size = p_filesz;
        }
    }
    if (rx_va != 0x00100000u || rx_size < 0x10000u || rx_size > 0x400000u ||
        rw_va < rx_va + rx_size || rw_size < 0x1000u || rw_size > 0x200000u)
        return;

    if (!dio_symbols_resolve_from((const uint8_t *)(uintptr_t)rx_va, rx_va, rx_size,
                                        (const uint8_t *)(uintptr_t)rw_va, rw_va, rw_size,
                                        dio_live_dlsym, NULL, &g_dio_symbols)) {
        len = snprintf(msg, sizeof(msg), "[dio-symbols] image guard failed stage=%d\n",
                       g_dio_symbols.fail_stage);
        if (len > 0 && (size_t)len < sizeof(msg)) (void)write(2, msg, (size_t)len);
    }
}

const struct dio_symbols *dio_symbols(void)
{
    pthread_once(&g_dio_symbols_once, dio_symbols_init_once);
    return g_dio_symbols.valid ? &g_dio_symbols : NULL;
}

#endif /* CARPLAY_DIO_SYMBOLS_IMPL */
#endif /* CARPLAY_DIO_SYMBOLS_H */
