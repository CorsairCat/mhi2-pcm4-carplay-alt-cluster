# PCM4 and Audi: full flow and remaining recovery work

Review date: 2026-11-01. PCM4 baseline: current `r8-menu20-recovery`
source and packaged candidate. The reported failure has no failure-time capture,
and the candidate installed during that failure is not confirmed. A reachable
failure in code is a hypothesis, not a diagnosis of the car.

Audi native baseline: saved source at commit
`d5b51417185fa0afefe726fa2df82815693723fd`.
Java comparison: upstream `ClusterGate.java` retrieved during this review;
the linked `main` version can change. Imported core provenance and hashes are in
`native/audi_alt111/UPSTREAM.md`.

## End-to-end comparison

| Step | Audi approach | Current PCM4 approach | Assessment |
|---|---|---|---|
| Install and boot | MU1438 native hook, Java gate and renderer integration | MU1476-specific hook offsets and ABI, patched Java entry, sealed backup/restore, enable and autostart flags | Keep Porsche installation and identity checks. Audi binaries cannot replace these. |
| Hook initialization | Hook existing AirPlay service and start automatic supervisor | Verify exact target identity and hook prologues, prepare seven hooks, install with rollback, launch supervisor when enabled | Same role; firmware-specific implementation is required. |
| Supervisor lifetime | Hook launches supervisor once; supervisor starts renderer up to three times | Hook launches once; supervisor also allows three renderer launches, with two seconds between attempts | Neither guarantees supervisor recovery. PCM4 adds a flat-lock handoff hazard described below. |
| Phone security | Retain auxiliary session key and reset old receiver before replacing state | Stock security first; cancel old commands, stop/join old receiver, wipe old key, retain new valid session | Same essential ordering; never manufacture or reuse a stale security session. |
| Auxiliary display advertisement | Audi dimensions, safe/view areas and physical size | Porsche 448×448 profile with Porsche safe area | Intentionally different geometry. |
| Stream SETUP | Stock processing first; identify stream 111, reserve port and append its response | Same sequence, matching the retained security session; try permitted ports 6000, 7001, 7100 and 6200 | Preserve the sequence. No firewall modifications are needed for this comparison. |
| START and control requests | Account for SETUP/START ordering; show UI, update view area and request keyframes | Same overall ordering, using the imported Audi control core and serialized command worker | A queued or successful request does not prove that frames reached the cluster. |
| Phone packets | Continuous CTR state, codec configuration, video AUs, private stream teardown | Same fundamentals; bounded packet lengths; empty CONFIG/FRAME ignored; old worker joined before session replacement | Do not reset encryption per packet or treat an empty frame as disconnect. |
| Video validation and resync | `alt111_control`, `alt111_resync`, `alt111_video` | Those core files and header are copied byte for byte | The core is already reused. Adapter and lifecycle behavior still differ. |
| Local video transport | Hook listens on loopback 19820; renderer connects | Renderer listens on loopback 19820; hook video worker connects | Opposite endpoint direction, with complete framed AUs. Direction alone is not evidence of a fault. Both ends must retry and re-prime correctly. |
| Renderer startup | Explicit libKD initialization, Audi NvSS parameters; context declared by runtime | Vendor-owned KD lifecycle; Porsche output 0/layer 60/type 0; Java declares context 900 before stock DSI publication | Keep platform adaptations. Audi output 1/type 8 and its initialization sequence are not interchangeable with verified Porsche settings. |
| First-frame readiness | Renderer activity marker gates takeover | Publish readiness only after successful decode; validate generation/frame count; alternate two marker slots | Current PCM4 avoids the transient missing-marker race previously observed. |
| Display takeover | Java allows takeover from any eligible navigation context 72–77 when requested navigation and renderer are live | Porsche preserves raw/KDK mapping and listener, but reconciliation requires current context to equal the saved mapped request | Remaining parity gap: a fresh renderer can be ignored after another navigation context becomes current. |
| Other cluster pages | Navigation eligibility limits takeover | Same restriction, plus Porsche context-collision guards | Keep page priority and collision checks when broadening navigation reconciliation. |
| Quiet/static video | Heartbeat during active transport; bounded recovery after interruption | Heartbeat every 500 ms while live, with the last decoded picture retained during quiet video | Intentional user requirement: no stock fallback merely because a map is static. |
| Actual transport loss | Retain surface during a roughly three-second recovery window | EOF/session failure withdraws readiness and closes the display session; a valid new stream can reopen it | Different policy. A bounded EOF recovery window could reduce flashes, but must distinguish a recoverable local transport break from a real phone/session end. |
| Renderer crash | Supervisor relaunches, within its three-launch limit | Same, plus an independent 15-second main-loop progress watchdog that exits only the renderer | Recovery candidate covers a blocked renderer call as well as process exit. Quiet video alone does not trip it. Hardware recovery remains unqualified. |
| Java exception | Log, wait and retry | Recovery candidate now retries thrown failures after 500 ms; explicit collision/interruption guards remain | Fixed for thrown exceptions. A blocked Java/OEM call is a separate case. |
| Phone teardown/reconnect | Private 111 lifecycle separate from stock 110; new session rebuilds source | Same principle; new security/SETUP/START rebuild source state | Phone reconnect cannot be expected to repair a missing supervisor or a Java ownership problem. |
| Process-owner restart | No PCM4-style flat supervisor lock in the saved shell; runtime uses a kernel-owned UDP singleton | Renderer has a kernel-owned listening socket, but supervisor uses an exclusive flat file | Renderer singleton is not a supervisor ownership protocol. Stale lock or old-owner retirement can prevent a new supervisor. |
| Diagnostics | Decode-time/frame reporting; append-only runtime and Java logs in the reviewed source | Decode timing, sampled process CPU, bounded numeric/Java logs and latest watchdog fault; vendor stdout/stderr suppressed in auto mode | Keep bounded logging. GPU utilization is not available from the validated instrumentation. |
| Other Audi integration | Navigation labels/cache and steering-wheel zoom integration | No equivalent full feature set | Separate feature scope, not evidence for the reported delayed failure. |

Audi source references: [runtime](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/d5b51417185fa0afefe726fa2df82815693723fd/carplay/src/native/cluster_runtime.c),
[supervisor](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/d5b51417185fa0afefe726fa2df82815693723fd/carplay/bin/cluster_supervisor.sh),
[hook](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/d5b51417185fa0afefe726fa2df82815693723fd/carplay/src/native/libaltscreen111_mu1438.c),
[Java gate](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/main/hmi/src/local/mu1438/ClusterGate.java).

## How to close the remaining gaps

### 1. Navigation ownership reconciliation

Acquire context 900 when readiness is fresh, the latest requested page is
navigation, and the current page is any eligible navigation context. Keep
Porsche's synchronized latest-request check, raw-context replay, original
listener and collision/disable guards. Do nothing if already at 900.

Example: requested=72, current=73, fresh decoded readiness. Today reconciliation
does nothing; the proposed behavior reacquires 900. Requested media or a current
non-navigation priority page must still prevent takeover.

Verify 72→73/77 transitions, a newer non-navigation request racing reconciliation,
stale readiness, restoration, collisions and disable against the actual Porsche
ABI tests. Simply copying Audi's `switchContext(900, 1, null)` would discard
necessary Porsche handling.

### 2. Supervisor ownership and handoff

Replace reliance on a persistent flat file with a verified ownership mechanism
whose authoritative resource is released by the kernel on process death. Audi's
runtime socket illustrates that principle; its renderer singleton by itself
does not serialize our supervisors.

Give supervisor startup outcomes distinct meanings: another valid owner is
retiring, disabled/stopped, target failure, and renderer retry budget exhausted.
Permit a bounded retry only for a verified transient handoff. Do not repeatedly
reset the three-launch budget, delete an unexplained lock or kill a saved PID.
The hook launcher currently waits once and returns, so this requires launcher
and supervisor changes together.

Verify old owner/new owner overlap, unexpected supervisor death, duplicate
launches, manual/automatic exclusion, disable during handoff and restart-limit
preservation. No OEM process needs to be killed on the car to establish these
host-side properties.

### 3. Track each boundary instead of treating all failures as renderer crashes

Add a small bounded health snapshot containing owner/supervisor/runtime identity,
source session/config/IDR generation, received/delivered/decoded counts, queue
occupancy/drops, last progress times, readiness age and Java requested/current
contexts. Record memory, descriptor and thread trends during evidence collection.
CPU and decode wall time alone do not establish a memory leak or GPU saturation.

| Failure-time evidence | Recovery target |
|---|---|
| Runtime absent, supervisor absent or refused startup | Supervisor ownership/handoff |
| Runtime repeatedly exits, third launch exhausted | Preserve final fault and stop the loop; fix the triggering failure before increasing retry policy |
| Runtime alive, main-loop watchdog fault | Renderer/vendor call; use existing isolated restart and test whether hardware resources reopen |
| Source stops but renderer loop remains live | Source/control/session state, codec priming and bounded keyframe reacquire |
| Decode and readiness continue but current context is stock navigation | Java reconciliation/display ownership |
| Decode/readiness/context all look correct but physical image is missing | OEM presentation/plane state; more process restarts are not a demonstrated fix |
| Memory/descriptors/threads grow throughout the run | Identify the growing process/resource before changing buffers or restart policy |

A partially received phone packet can prevent its receive worker's usual resync
loop from running. A stock control dispatch that never returns is also outside
the callback timeout. These need separate progress evidence and a bounded
recovery design; the renderer watchdog does not cover them. Never synthesize
new encryption/session state to recover a stalled stream.

## Expected validation and practical limits

Already implemented in the recovery candidate: transient Java exception retry,
independent renderer watchdog, bounded automatic logging, frame-hold behavior,
two-slot readiness and bounded renderer relaunches. Native builds, host tests and
Porsche Java ABI checks were previously completed for that candidate.

The navigation reconciliation change, supervisor handoff design and expanded
health snapshot above are proposed work, not changes in the shipped archive.
This review changes documentation only; it does not rebuild binaries or update
an SD card.

After implementing those changes, run a 30–60 minute hardware soak with static
and changing maps, route start/cancel, navigation-context changes, other cluster
pages and phone reconnect. Collect early and at failure before rebooting.
Validate renderer crash/hang recovery and owner handoff in controlled tests;
then qualify the supported recovery cases on the actual unit.

Expected behavior: static video keeps the last image; an eligible navigation
transition reacquires projection; real disconnect restores stock; reconnect
rebuilds the source; a renderer failure gets bounded recovery attempts. This is
not a guarantee against OEM kernel/driver failure, an indefinitely blocked hook
inside the OEM process, or exhaustion of the restart budget. Current evidence
does not establish which failure caused the reported 10–15 minute loss.


## Implementation follow-up

The r8-menu20-parity candidate now implements navigation reacquisition,
kernel-owned supervision with bounded handoff/replacement and a persistent
per-owner renderer budget, supervisor-parent monitoring, bounded health snapshots
and early/late resource capture. See PCM4_PARITY_UPGRADE_20261101.md for validation,
limitations and the matched upgrade. The earlier proposed-work statements above
record the review baseline; the implementation has not been tested on the car.
