# Audi / PCM4 disconnect and reconnect review

Candidate: `r8-menu20-reconnect`, based on `r8-menu20-handling`.
Comparison source: private pinned Audi implementation at commit
`d5b51417185fa0afefe726fa2df82815693723fd` and the imported alt111 cores.

## Confirmed differences corrected

1. Repeated SETUP on the same CF session calls the shared control core's
   reacquire operation. That operation cancels a pending transaction, but our
   adapter left its callback token active until the next dispatch. A late reply
   could be counted as current, or a worker tick could record a false timeout
   against the cleared deadline. Invalidate the token when reacquire succeeds.
   Preserve it when the core returns BUSY: that transaction remains valid.
   Audi's control completion carries session/request identities; our opaque OEM
   callback token must preserve equivalent cancellation semantics.
2. Audi finalizes stream AES on receiver EOF. PCM4 previously retained the
   inactive cipher until the next explicit stop/setup. Finalize and wipe it in
   the exiting worker too. The lifecycle caller joins that worker before any
   replacement cipher is initialized; subsequent cleanup is idempotent.
3. The outer receiver and Audi permit an 8 MiB Screen body, but our crypto
   wrapper still rejected lengths above 512000 bytes. That caused a disconnect
   on a larger encrypted AU. Match the bounded 8 MiB outer limit. This changes
   no allocation sizes and does not relax codec/AU validation. The legacy
   controlled Screen parser retains its own 512000-byte input bound.

## Lifecycle comparison

| Event | Audi | PCM4 candidate |
| --- | --- | --- |
| Phone socket EOF | Close transport, finalize AES, end video generation. | Same, including immediate AES cleanup. |
| Phone reconnect | A fresh SETUP starts a new transport/cipher generation. | Same; do not reaccept a socket using an old AES counter. |
| Replacement key/setup | Stop and join old worker before reusing global cipher. | Same, with lifecycle serialization and CF session association. |
| New phone session | Replace session ownership and reject old command completions. | New retained session/key, monotonic callback token, canceled prior owner. |
| Delayed old session teardown | Reference-specific lifecycle policy. | Matching CF session required before private receiver/key cleanup. Test confirms it cannot stop the new receiver. |
| Repeated stream111 SETUP | Bounded STOP, SHOW, KEYFRAME reacquisition. | Shared control core; canceled callback token now invalidated immediately. |
| Partial main stream110 teardown | Preserve auxiliary stream111. | Same; existing hook tests cover this. |
| Auxiliary111 teardown | Release projection, stop auxiliary transport. | Same; preserve session key for a later111 SETUP. |
| Full teardown | End private session and key association. | Same; clear key, started state and retained CF session. |
| Renderer disconnect | Detach consumer, connect replacement, require config/IDR. | Shared video/resync cores; new local framed connection and decoder generation. |
| Cancel while reading partial header | Shutdown socket and join worker. | Polling/shutdown ends reception; regression checks under one second. |

The renderer's EOF becomes observable when a send encounters it; an idle source
does not prove a live decoder. Readiness remains tied to decoder progress and
marker freshness. Closing a phone stream ends the local consumer, and the
runtime withdraws readiness. Reconnection does not authorize showing an old frame.

## Faster routine port check

`controlled-test/ports.sh` now checks only 6000,7001,7100,6200 by default,
including the preflight require-free mode. It skips all-process descriptor
enumeration, interface/socket tables and PF/config dumps. Those expensive
diagnostics remain explicitly available with `sh controlled/ports.sh ports-full`
from the SD's `pcm4-tests` directory. The helper's existing `ports` and
`ports-require-free` commands retain their broad diagnostic behavior.

No timeout or speed claim is inferred for the actual QNX commands. This removes
the broad scans from routine execution; on-car elapsed time remains to measure.
No firewall rules or candidate order change. SETUP still bind/listens before
publishing its port, so a preflight result is not treated as a reservation.

## Validation and limits

Host sanitizer tests cover a reply held across same-session reacquisition,
late old-session replies, a new session/key/connection ID followed by the old
session's delayed full teardown, phone EOF cipher cleanup, larger 768 KiB AUs,
renderer reconnect/IDR priming, 12 MiB intake with a stalled renderer, 100
setup/teardown cycles, partial reads and allocation failures. Port tests cover
all four busy, a free fallback, reservation release and quick-script exit status.

The full native QNX toolchain rebuild and target import checks are recorded in
`private/releases/r8-menu20-reconnect-build/`. Compiled QNX mocks are not vehicle
execution. Actual encrypted phone decoding, unplug/replug recovery and Porsche
HMI restoration still require a returned car log. The last returned phone run
reached TCP connection but failed before any source AU; it cannot validate those
later states. Stage5 remains locked.
