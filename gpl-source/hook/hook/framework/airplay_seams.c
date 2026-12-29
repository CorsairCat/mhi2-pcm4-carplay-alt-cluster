/*
 * Framework-owned stock libairplay interpositions.
 *
 * Three entry points are wanted by more than one module, and an ELF symbol has
 * exactly one definition in this shared object.  They used to be defined in
 * altscreen_hook.c, which therefore called eight audio functions on the audio
 * module's behalf.  Here the seam belongs to no module: it calls stock, then
 * hands the same objects to every module that declared the matching callback
 * in hook_airplay_seams_t, in module priority order.
 *
 * Nothing in this file knows what any module does with them.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev)
 */

#include "hook_framework.h"
#include <errno.h>
#ifdef HOOK_TOUCH_CURSOR
#include "../touch_cursor/pinch.h"
#endif
#include "state_trace.h"

DEFINE_LOG_MODULE(SEAM);

/* Assigned before stock runs, so a late completion from a superseded RTSP
 * session can be recognised as stale by any module that caches per-session
 * state (altScreen's display advert, the audio capture files). */
static volatile uint32_t g_setup_sequence;
#if ENABLE_STATE_TRACE
static pthread_mutex_t g_airplay_trace_lock = PTHREAD_MUTEX_INITIALIZER;
static void *g_airplay_trace_session;
static uint32_t g_airplay_trace_generation;
static uint32_t g_airplay_trace_setup_ordinal;

static uint32_t seam_trace_note_session(void *session, int *is_new,
                                        uint32_t *setup_ordinal)
{
    uint32_t generation;
    pthread_mutex_lock(&g_airplay_trace_lock);
    *is_new = 0;
    if (session && session != g_airplay_trace_session) {
        g_airplay_trace_session = session;
        g_airplay_trace_generation++;
        if (!g_airplay_trace_generation) g_airplay_trace_generation++;
        g_airplay_trace_setup_ordinal = 0;
        *is_new = 1;
    }
    *setup_ordinal = ++g_airplay_trace_setup_ordinal;
    generation = g_airplay_trace_generation;
    pthread_mutex_unlock(&g_airplay_trace_lock);
    return generation;
}

static uint32_t seam_trace_current_session(void *session)
{
    uint32_t generation;
    pthread_mutex_lock(&g_airplay_trace_lock);
    generation = session && session == g_airplay_trace_session ?
                 g_airplay_trace_generation : 0;
    pthread_mutex_unlock(&g_airplay_trace_lock);
    return generation;
}

static uint32_t seam_trace_end_session(void *session, int full)
{
    uint32_t generation;
    pthread_mutex_lock(&g_airplay_trace_lock);
    generation = session && session == g_airplay_trace_session ?
                 g_airplay_trace_generation : 0;
    if (full && generation) {
        g_airplay_trace_session = 0;
        g_airplay_trace_setup_ordinal = 0;
    }
    pthread_mutex_unlock(&g_airplay_trace_lock);
    return generation;
}
#endif

static uint64_t seam_now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

/* Every seam enters the framework the way the Cinemo boundaries do.  By the
 * time AirPlay runs, iAP2 has long since initialised the framework; calling
 * again is idempotent and guarantees the module table is populated even if
 * some future build reaches AirPlay first. */
static void seam_enter(void)
{
    hook_framework_init();
}

/* ── AirPlayCopyServerInfo ──────────────────────────────────────────────────
 * Returns the mutable /info dictionary stock just built, immediately before
 * dio serialises it into the HTTP response the phone reads.  Modules mutate it
 * in priority order; the _final pass runs after every mutation, for modules
 * that capture the finished object. */
typedef void *(*fn_copyinfo_t)(void *, void *, void *, void *);

HOOK_EXPORT void *AirPlayCopyServerInfo(void *session, void *qualifier, void *macAddr, void *outErr)
{
    static fn_copyinfo_t real;
    void *info;
    size_t i, n;

    seam_enter();
    if (!real) real = (fn_copyinfo_t)dlsym(RTLD_NEXT, "AirPlayCopyServerInfo");
    if (!real) { LOG_ERROR(LOG_MODULE, "AirPlayCopyServerInfo real==NULL"); return 0; }

#ifdef HOOK_TOUCH_CURSOR
    cursor_pinch_prepare(session);
#endif
    info = real(session, qualifier, macAddr, outErr);

    /* Unconditional: this is the ONLY seam that proves the phone reached us over
     * the carplay0 IP link.  Everything a module does below runs after control
     * SETUP, so a generation that never starts CarPlay used to leave no trace
     * here at all.  A failing generation WITH this line means NCM/HTTP are up
     * and the phone read /info and then declined CarPlay (protocol/content —
     * ours); a failing generation WITHOUT it means the phone never reached us
     * (cable/pairing). */
    {
        static int info_calls;
        hook_note_ncm_carrier("airplay_info");
        LOG_INFO(LOG_MODULE, "/info #%d session=%p qualifier=%p out=%p",
                 ++info_calls, session, qualifier, info);
        STATE_TRACE("AIRPLAY_INFO",
                    "air_gen=%u session=%p response=%d call=%d",
                    (unsigned)seam_trace_current_session(session), session,
                    info ? 1 : 0, info_calls);
    }
    if (!info) return info;

    n = hook_framework_module_count();
    for (i = 0; i < n; i++) {
        const hook_module_def_t *def = hook_framework_module_at(i);
        if (def && def->airplay.on_server_info) def->airplay.on_server_info(session, info);
    }
    for (i = 0; i < n; i++) {
        const hook_module_def_t *def = hook_framework_module_at(i);
        if (def && def->airplay.on_server_info_final)
            def->airplay.on_server_info_final(session, info);
    }
    return info;
}

/* ── AirPlayReceiverSessionSetup ────────────────────────────────────────────
 * Modules see the request before stock (the only chance to record what stock
 * is about to reject), then the response.  `result` is threaded through every
 * callback exactly the way the old single wrapper threaded its local `ret`: a
 * module gates its own work on setup->result == 0 and writes a non-zero error
 * into it when it cannot fulfil the contract it just advertised. */
typedef int (*fn_sess_setup_t)(void *, void *, void **, int);

HOOK_EXPORT int AirPlayReceiverSessionSetup(void *session, void *request, void **respOut, int a4)
{
    static fn_sess_setup_t real;
    hook_setup_ctx_t setup;
    uint64_t beginMs, realDoneMs, doneMs;
    unsigned long realMs, hookMs;
#if ENABLE_STATE_TRACE
    uint32_t airplayGeneration, setupOrdinal;
    int newSession;
#endif
    size_t i, n;

    seam_enter();
    if (!real) real = (fn_sess_setup_t)dlsym(RTLD_NEXT, "AirPlayReceiverSessionSetup");
    if (!real) { LOG_ERROR(LOG_MODULE, "SessionSetup real==NULL"); return kBadReferenceErr; }

    memset(&setup, 0, sizeof(setup));
    setup.session = session;
    setup.request = request;
    setup.sequence = __sync_add_and_fetch(&g_setup_sequence, 1);
#if ENABLE_STATE_TRACE
    airplayGeneration = seam_trace_note_session(session, &newSession,
                                                &setupOrdinal);
#endif
    STATE_TRACE("AIRPLAY_SETUP_BEGIN",
                "setup_seq=%u air_gen=%u setup_ordinal=%u session_edge=%s "
                "session=%p request=%d",
                (unsigned)setup.sequence, (unsigned)airplayGeneration,
                (unsigned)setupOrdinal, newSession ? "new" : "existing",
                session, request ? 1 : 0);

    n = hook_framework_module_count();
    for (i = 0; i < n; i++) {
        const hook_module_def_t *def = hook_framework_module_at(i);
        if (def && def->airplay.on_setup_request) def->airplay.on_setup_request(&setup);
    }

    beginMs = seam_now_ms();
    if (!setup.result) setup.result = real(session, request, respOut, a4);
    else if (respOut) *respOut = NULL;
    realDoneMs = seam_now_ms();

    /* Run even when stock produced no response: recording that stock rejected
     * a stream outright is exactly what the type-103 work needed.  A callback
     * that needs the dictionary checks setup->response itself. */
    setup.response = (respOut && *respOut) ? *respOut : NULL;
    for (i = 0; i < n; i++) {
        const hook_module_def_t *def = hook_framework_module_at(i);
        if (def && def->airplay.on_setup_response) def->airplay.on_setup_response(&setup);
    }
    for (i = 0; i < n; i++) {
        const hook_module_def_t *def = hook_framework_module_at(i);
        if (def && def->airplay.on_setup_response_final)
            def->airplay.on_setup_response_final(&setup);
    }

    doneMs = seam_now_ms();
    realMs = (beginMs && realDoneMs >= beginMs) ? (unsigned long)(realDoneMs - beginMs) : 0;
    hookMs = (realDoneMs && doneMs >= realDoneMs) ? (unsigned long)(doneMs - realDoneMs) : 0;
    LOG_INFO(LOG_MODULE,
             "STARTUP SETUP timing seq=%u real=%lums hook=%lums total=%lums ret=%d%s",
             (unsigned)setup.sequence, realMs, hookMs, realMs + hookMs,
             setup.result, ap_status(setup.result));
    STATE_TRACE("AIRPLAY_SETUP_DONE",
                "setup_seq=%u air_gen=%u setup_ordinal=%u result=%d "
                "response=%d real_ms=%lu hook_ms=%lu",
                (unsigned)setup.sequence, (unsigned)airplayGeneration,
                (unsigned)setupOrdinal, setup.result,
                setup.response ? 1 : 0, realMs, hookMs);
    return setup.result;
}

/* Stock treats NULL, missing streams and an empty streams array alike. Resolve
 * only the CFLite readers needed here, independently of optional modules. */
static pthread_once_t seam_teardown_once = PTHREAD_ONCE_INIT;
static void *(*seam_td_string)(void *, const char *, unsigned);
static void *(*seam_td_typed_get)(const void *, const void *, uint32_t, int32_t *);
static uint32_t (*seam_td_array_type)(void);
static long (*seam_td_count)(const void *);
static void (*seam_td_release)(const void *);

static void seam_teardown_resolve(void)
{
    seam_td_string = (void *(*)(void *, const char *, unsigned))
        dlsym(RTLD_DEFAULT, "CFStringCreateWithCString");
    seam_td_typed_get = (void *(*)(const void *, const void *, uint32_t, int32_t *))
        dlsym(RTLD_DEFAULT, "CFDictionaryGetTypedValue");
    seam_td_array_type = (uint32_t (*)(void))dlsym(RTLD_DEFAULT, "CFArrayGetTypeID");
    seam_td_count = (long (*)(const void *))dlsym(RTLD_DEFAULT, "CFArrayGetCount");
    seam_td_release = (void (*)(const void *))dlsym(RTLD_DEFAULT, "CFRelease");
}

static int seam_teardown_is_full(void *request)
{
    void *key, *streams;
    int full;
    if (!request) return 1;
    pthread_once(&seam_teardown_once, seam_teardown_resolve);
    if (!seam_td_string || !seam_td_typed_get || !seam_td_array_type ||
        !seam_td_count || !seam_td_release) {
        LOG_ERROR(LOG_MODULE, "Cannot classify TEARDOWN: CFLite readers unavailable");
        return 0;
    }
    key = seam_td_string(NULL, "streams", 0x08000100);
    if (!key) return 0;
    streams = seam_td_typed_get(request, key, seam_td_array_type(), NULL);
    full = !streams || seam_td_count(streams) == 0;
    seam_td_release(key);
    return full;
}

/* ── AirPlayReceiverSessionTearDown ─────────────────────────────────────────
 * Normalize full-session requests to NULL for module callbacks; preserve the
 * original dictionary for stock. Nonempty lists remain selective. Every
 * module runs BEFORE stock, because stock frees the session
 * fields the modules' receiver threads are still reading.
 *
 * Deliberately NO HOOK_EVENT_DISCONNECT here.  A full AirPlay teardown is an
 * AirPlay-layer event; the iAP2 link (and thus RGD component_valid) survives
 * it.  Firing DISCONNECT would clear RGD state that only a new iAP2 Identify
 * restores, stranding RGI dead across an AirPlay restart.  The authoritative
 * per-session reset stays on IAP2_MSG_IDENTIFY_START. */
typedef int (*fn_sess_teardown_t)(void *, void *, int, int);

/* ── 0.8.0-rc2 PCM4 teardown guard ─────────────────────────────────────────
 * Stock 210 frees the session's clock and jitter buffers in a full teardown
 * and does not clear them.  A second full teardown of the same session (the
 * SETUP failure path tears down, then the connection close tears down again)
 * or two teardowns at once on different threads free them twice: the crash
 * dumps of 0.7.20 show AirTunesClock_Finalize+0x50 and RTPJitterBufferFree+0x78
 * under AirPlayReceiverSessionTearDown.  Every stock caller reaches this entry
 * through the PLT (Setup's failure exit and both server paths), so here
 * teardowns of one session run one at a time, and once a full teardown has
 * run, later ones for that session (full or selective) are skipped.  A new
 * session from AirPlayReceiverSessionCreate (one PLT call in the server) at
 * an address used before clears the mark; a SETUP on a session that was
 * already torn down does not. */
#define SEAM_TD_SLOTS 8
typedef struct {
    void *session;
    int full_done;
    int running;
    pthread_t owner;
    uint64_t used_ms;
} seam_td_slot_t;
static pthread_mutex_t g_td_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_td_cond = PTHREAD_COND_INITIALIZER;
static seam_td_slot_t g_td_slots[SEAM_TD_SLOTS];

/* With g_td_lock held. The least recently used idle slot is reused; NULL
 * when every slot is mid-teardown (the caller then passes through). */
static seam_td_slot_t *seam_td_slot(void *session)
{
    seam_td_slot_t *slot = NULL;
    int i;
    for (i = 0; i < SEAM_TD_SLOTS; i++)
        if (g_td_slots[i].session == session) return &g_td_slots[i];
    for (i = 0; i < SEAM_TD_SLOTS; i++) {
        seam_td_slot_t *s = &g_td_slots[i];
        if (s->running) continue;
        if (!slot || !s->session || s->used_ms < slot->used_ms) slot = s;
        if (!s->session) break;
    }
    if (!slot) return NULL;
    memset(slot, 0, sizeof(*slot));
    slot->session = session;
    return slot;
}

/* A new session at this address: forget an old full teardown. */
static void seam_td_forget(void *session)
{
    int i;
    if (!session) return;
    pthread_mutex_lock(&g_td_lock);
    for (i = 0; i < SEAM_TD_SLOTS; i++)
        if (g_td_slots[i].session == session && !g_td_slots[i].running)
            memset(&g_td_slots[i], 0, sizeof(g_td_slots[i]));
    pthread_mutex_unlock(&g_td_lock);
}

/* 1: this caller runs the teardown (call seam_td_end after). 0: skip it.
 * 2: a nested call from inside the running teardown on this thread: pass. */
static int seam_td_begin(void *session, int full, int reason)
{
    seam_td_slot_t *slot;
    int run;
    if (!session) return 2;
    pthread_mutex_lock(&g_td_lock);
    slot = seam_td_slot(session);
    if (!slot || (slot->running && pthread_equal(slot->owner, pthread_self()))) {
        pthread_mutex_unlock(&g_td_lock);
        return 2;
    }
    if (slot->running) {
        struct timespec until;
        int timed_out = 0;
        LOG_INFO(LOG_MODULE, "TEARDOWN session=%p %s waits for the one in progress (reason=%d)",
                 session, full ? "full" : "stream", reason);
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += 5;
        while (slot->running && slot->session == session && !timed_out)
            timed_out = pthread_cond_timedwait(&g_td_cond, &g_td_lock, &until) == ETIMEDOUT;
        if (timed_out) {
            /* Never run two at once; never block the caller for good. */
            pthread_mutex_unlock(&g_td_lock);
            LOG_INFO(LOG_MODULE, "TEARDOWN session=%p still in progress after 5 s; this one skipped",
                     session);
            return 0;
        }
        slot = seam_td_slot(session);
        if (!slot) {
            pthread_mutex_unlock(&g_td_lock);
            return 2;
        }
    }
    run = !slot->full_done;
    if (run) {
        slot->running = 1;
        slot->owner = pthread_self();
    }
    slot->used_ms = seam_now_ms();
    pthread_mutex_unlock(&g_td_lock);
    if (!run)
        LOG_INFO(LOG_MODULE, "TEARDOWN session=%p %s skipped: session already torn down (reason=%d)",
                 session, full ? "full" : "stream", reason);
    return run;
}

static void seam_td_end(void *session, int full)
{
    int i;
    pthread_mutex_lock(&g_td_lock);
    for (i = 0; i < SEAM_TD_SLOTS; i++) {
        if (g_td_slots[i].session != session) continue;
        g_td_slots[i].running = 0;
        if (full) g_td_slots[i].full_done = 1;
    }
    pthread_cond_broadcast(&g_td_cond);
    pthread_mutex_unlock(&g_td_lock);
}

/* Stock 210: AirPlayReceiverSessionCreate(&session, &params), result 0 on
 * success (AirTunesServer's SETUP handler, the only caller). */
typedef int (*fn_sess_create_t)(void **, const void *);

HOOK_EXPORT int AirPlayReceiverSessionCreate(void **outSession, const void *params)
{
    static fn_sess_create_t real;
    int result;
    if (!real) real = (fn_sess_create_t)dlsym(RTLD_NEXT, "AirPlayReceiverSessionCreate");
    if (!real) return kBadReferenceErr;
    result = real(outSession, params);
    if (result == 0 && outSession && *outSession) seam_td_forget(*outSession);
    return result;
}

HOOK_EXPORT int AirPlayReceiverSessionTearDown(void *session, void *request, int reason, int a4)
{
    static fn_sess_teardown_t real;
    size_t i, n;
    int full, guard;

    seam_enter();
    if (!real) real = (fn_sess_teardown_t)dlsym(RTLD_NEXT, "AirPlayReceiverSessionTearDown");
    full = seam_teardown_is_full(request);
    guard = seam_td_begin(session, full, reason);
    if (!guard) return 0;

    STATE_TRACE("AIRPLAY_TEARDOWN",
                "air_gen=%u scope=%s session=%p reason=%d request=%d",
                (unsigned)seam_trace_end_session(session, full),
                full ? "full" : "stream", session, reason,
                request ? 1 : 0);

    n = hook_framework_module_count();
    for (i = 0; i < n; i++) {
        const hook_module_def_t *def = hook_framework_module_at(i);
        if (def && def->airplay.on_teardown)
            def->airplay.on_teardown(session, full ? NULL : request, reason);
    }

    if (!real) {
        if (guard == 1) seam_td_end(session, full);
        return reason;
    }
    int result = real(session, request, reason, a4);
    for (i = 0; i < n; i++) {
        const hook_module_def_t *def = hook_framework_module_at(i);
        if (def && def->airplay.on_teardown_final)
            def->airplay.on_teardown_final(session, full ? NULL : request, reason);
    }
    if (guard == 1) seam_td_end(session, full);
    return result;
}

/* ── AirPlayReceiverSessionControl ──────────────────────────────────────────
 * Stock 210's _requestProcessCommand calls this exported entry through the PLT
 * for every RTSP POST /command request.  Modules run in priority order before
 * stock (where a module may claim commands stock 210 rejects with -6714, such
 * as suggestUI, by setting control.handled = 1) and after stock (where audio
 * caches/publishes the realtime render clock on updateFeedback). */
typedef int (*fn_sess_control_t)(void *, uint32_t, const void *, const void *,
                                 const void *, void **);

HOOK_EXPORT int AirPlayReceiverSessionControl(void *session, uint32_t flags, const void *command,
                                              const void *qualifier, const void *params,
                                              void **responseOut)
{
    static fn_sess_control_t real;
    hook_control_ctx_t control;
    size_t i, n;

    seam_enter();
    if (!real) real = (fn_sess_control_t)dlsym(RTLD_NEXT, "AirPlayReceiverSessionControl");

    memset(&control, 0, sizeof(control));
    control.session = session;
    control.flags = flags;
    control.command = command;
    control.qualifier = qualifier;
    control.params = params;
    control.response_out = responseOut;
    control.feedback_nonmedia = 1;

    n = hook_framework_module_count();
    for (i = 0; i < n; i++) {
        const hook_module_def_t *def = hook_framework_module_at(i);
        if (def && def->airplay.on_control)
            def->airplay.on_control(&control);
    }

    if (!control.handled) {
        if (!real) {
            LOG_ERROR(LOG_MODULE, "SessionControl real==NULL");
            return kNotHandledErr;
        }
        control.result = real(session, flags, command, qualifier, params, responseOut);
    }

    for (i = 0; i < n; i++) {
        const hook_module_def_t *def = hook_framework_module_at(i);
        if (def && def->airplay.on_control_response)
            def->airplay.on_control_response(&control);
    }
    return control.result;
}
