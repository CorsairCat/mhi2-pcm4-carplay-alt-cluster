#ifndef CARPLAY_SI_CONTROLLER_H
#define CARPLAY_SI_CONTROLLER_H
#include "si_wire.h"
#include "si_media_watch.h"
#include "si_child_state.h"

#define SI_CONTROL_REQUESTS 32u
#define SI_CONTROL_PHONES 8u
struct si_native_status { int32_t app, state; uint32_t device; };
struct si_native_ops {
    int (*snapshot)(void *, struct si_native_status *);
    int (*upsert)(void *, uint32_t *, const char *, const char *);
    int (*remove)(void *, uint32_t);
    int (*activate)(void *, uint32_t, uint32_t);
    int (*cancel)(void *, uint32_t);
    int (*alive)(void *, uint32_t);
    int (*child_state)(void *, uint32_t, uint32_t, uint32_t);
    /* Finish a wireless cleanup whose stop notification never arrived.
     * Returns 1 only when SI was in that exact stalled state. */
    int (*release_cleanup)(void *);
};
void si_control_init(uint64_t epoch, const struct si_native_ops *ops);
/* submit returns 1 for a new queued request, 0 for an immediate reply.
 * A slot remains owned until execution/rejection; retries do not re-enqueue. */
int si_control_submit(const struct si_request *, unsigned *slot, struct si_reply *);
void si_control_reject(unsigned slot);
void si_control_execute(unsigned slot, void *native_context);
void si_control_result(unsigned slot, struct si_reply *);
void si_control_tick(void *native_context);
int si_control_media_target(struct si_media_target *);
void si_control_media_ended(const struct si_media_target *);
int si_control_wireless(uint32_t device);
int si_control_prepare(uint32_t device);
int si_control_connect_wireless(void *native_context, uint32_t device);
void si_control_manual_connect(uint32_t device);
int si_control_before_connect(void *native_context, uint32_t device, uint32_t app);
int si_control_child(uint32_t *session, uint32_t *link);
void si_control_child_started(uint32_t session, uint32_t pid);
/* The spawn interposer reports the wired CarPlay child so a wired release is
 * published only after that process has exited. */
void si_control_wired_child_started(uint32_t pid);
uint64_t si_control_epoch(void);
uint32_t si_control_owner_pid(void);
/* 0.7.16, charge-only cable during wireless CarPlay. Stock SI answers a USB
 * iPhone that may not start CarPlay with the iAP1 launch flag and a port reset
 * (iPod mode), which takes the running wireless session down with it.
 * Both calls come from SI's own threads: a few loads under the mutex, no I/O.
 *
 * si_control_iap1_hold: 1 while a wireless session owns SI (the active phone
 * has a session, is present, is not being removed and no wired hand-over is
 * pending: the si_control_child test), or when `device` itself is a wireless
 * phone record. The caller then skips the stock iAP1 trigger.
 * si_control_iap1_file_hold: the same for the flag file itself; 1 only for a
 * launch flag path (not the "_request" flag) while a wireless session owns SI.
 * Each 1 is counted; si_control_tick writes the two counts to the log. */
int si_control_iap1_hold(uint32_t device);
int si_control_iap1_file_hold(const char *path);
void si_control_iap1_counts(unsigned *held, unsigned *file_held);
int si_control_cleanup_begun(void *ctx);
int si_control_submit_child_state(const struct si_child_state *,unsigned *,struct si_reply *);
/* Test/diagnostic hooks for cold-start last_used clock and policy inspection. */
void si_control_set_clock_for_test(uint64_t (*fn)(void));
void si_control_set_hmi_settle_for_test(uint64_t ms);
void si_control_policy_snapshot(int *wireless, int *usb, int *auto_conn, char *last_used, size_t last_cap);
#endif
