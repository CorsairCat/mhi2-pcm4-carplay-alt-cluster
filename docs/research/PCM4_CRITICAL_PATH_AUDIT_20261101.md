# Delayed override loss: critical-path audit

Baseline: the ejected `r8-menu20-stream-progress` card and matching current production source. This investigation adds diagnostic probes and documentation only. It does not modify production code, compile a replacement car release, or change the ejected SD card.

Reported symptom: cluster override disappears after approximately 10–15 minutes; phone unplug/replug does not restore it. The exact resulting picture (frozen frame, black area, another page) remains unspecified. There is no new failure-time capture proving which candidate was running or which component stopped. Reachable failure paths below are not a diagnosis of that event.

## Findings, in priority order

### 1. Cached HMI readiness can outlive its marker while the poller is blocked

**Reproduced against the current release JAR and actual converted Porsche interface.**

`ProjectionBridge.select()` uses the volatile `ready` flag directly. Only the background worker refreshes it from the marker. If that worker waits for the OEM display-manager monitor or is stuck in an OEM method, the flag can remain true indefinitely. The nominal three-second marker TTL does not independently expire this cache on the intercepted stock request path.

The probe first established takeover, held the manager monitor, withdrew the marker, waited 3.5 seconds, and called `select()` from the monitor-owning thread. Result:

```
marker_present=false withdrawn_for_ms=3500 selected=900
```

Releasing the monitor allowed the worker to restore stock. This demonstrates a conditional failure of the stale-readiness guard, not a spontaneous lockup or the cause of the original 10–15-minute symptom. A genuinely blocked OEM monitor still prevents other threads from entering its protected methods.

Recommended correction: attach a short-lived freshness lease to the worker's last readiness observation and enforce its age in `select()` without filesystem I/O there. Reject clock rollback/stale lease. Preserve Porsche mapping, page priority, listener and collision guards. Test with the monitor held beyond TTL and with blocked reads, including a newer manager/request. This limits stale redirection; it does not release a deadlocked monitor or repair the driver.

### 2. Spawned children can retain hook socket ownership

**Reproduced host-side; QNX documents the same inheritance rule.**

The hook's phone listener, accepted phone socket and loopback video socket are created without `FD_CLOEXEC`. The autostart launcher uses `posix_spawn(..., NULL, ...)` for file actions; the supervisor's renderer file actions replace stdout/stderr but do not close other inherited descriptors. Only the supervisor's own UDP guard is explicitly close-on-exec.

A probe using the actual `pcm4_port_bind()` helper showed that a spawned child inherited the listener and the parent could not rebind after closing its descriptor. A separate connected-socket probe showed:

```
writer_cloexec=0 renderer_observed_eof_after_owner_close=0
writer_cloexec=1 renderer_observed_eof_after_owner_close=1
```

Thus closing a descriptor in the expected owner need not end its socket if a spawned child still owns a copy. This can retain resources or conceal transport termination. It requires spawn to occur while the relevant socket exists; it is not a leak on every ordinary reconnect. Initial startup often precedes socket creation. Supervisor replacement, busy handoff and overlapping/manual lifetimes require particular attention.

Important qualification: the listener probe closes its parent descriptor; the production phone stop path also calls `shutdown()` on its sockets. That operation affects the shared socket and was not modeled by this listener probe. The video output path closes without shutdown. Existing renderer owner/supervisor-death handling can also terminate a retained connection. A complete vehicle failure sequence through these conditions remains unproven.

Recommended correction: prevent inherited ownership of our descriptors, with failure handling and a real spawn/EOF regression. Setting close-on-exec after socket creation has a creation-to-fcntl race in a multithreaded process; use target-supported atomic creation where available or serialize our descriptor creation with our spawn path. Accepted descriptors need their own handling. Child descriptor isolation must preserve required stdio and must not close OEM descriptors in the parent. [QNX 6.5 posix_spawn documentation](https://www.qnx.com/developers/docs/6.5.0SP1.update/com.qnx.doc.neutrino_lib_ref/p/posix_spawn.html).

### 3. Keyframe recovery is rate-bounded, not bounded to three successful requests

**Reproduced with the exact imported Audi control and resync cores.**

Three attempts limit failed/missing command completions. If the peer acknowledges `forceKeyFrame` successfully but sends no IDR, the command failure counter resets, while the resync epoch remains unsatisfied and retries continue at a maximum backoff of four seconds. The adapter coalesces pending demand but allows a new demand after acknowledgment.

In a 15-minute virtual-time test with no new IDRs:

| Peer behavior | Commands sent | Control exhausted |
|---|---:|---|
| Success acknowledgment, no IDR | 227 | No |
| Missing acknowledgment | 3 | Yes |

This distinction corrects any interpretation that all recovery traffic stops after three requests. It does not mean each static map necessarily generates this many commands: IDRs, source progress and actual completion delays change the sequence.

A related additional gap appears after invalid video detaches a consumer: a new consumer needs an IDR before becoming primed, but the idle resync arming gate requires `consumer_primed`. The output connection asks for a keyframe once. A successful acknowledgment without a delivered IDR can leave that connection unprimed without this idle resync mechanism retrying it. A genuinely new valid session/config/IDR can recover; acknowledgment alone cannot.

Recommended correction: distinguish command acceptance from observed source IDR progress. Evaluate an explicit no-IDR recovery budget/backoff that also covers initial/reconnect priming, preserves static-image hold, and avoids repeated show/stop cycles. Do not feed dependent pictures to the Porsche decoder merely because a different platform supports concealment. This is most relevant if a wireless adapter is involved; the owner's transport for the original failure is not established here.

### 4. Vendor close failure is discarded before another session can open

**Code-supported cleanup gap; no actual vendor close failure observed.**

`pcm4_display_close()` returns the vendor close status and clears the application handle. Runtime session cleanup ignores both hide and close statuses, then continues accepting new connections. Open/configure failure cleanup similarly cannot establish that vendor close succeeded. This can turn a failing cleanup into repeated reopen attempts in the same renderer process.

The three-process-launch budget does not limit ordinary session opens within one renderer process. Consequently, it does not bound hypothetical per-session vendor leaks when close fails. The existing application queue allocation tests cannot detect that proprietary behavior.

Recommended correction: preserve and log hide/close failure stages; do not continue reopening in a process after failed vendor cleanup. Use a defined isolated-process exit and the existing bounded supervisor policy. Do not retry a cleared/possibly invalid handle blindly. Driver cleanup after process exit still requires hardware qualification.

### 5. Failure evidence collection can block before collecting resources

**Code-supported diagnostic gap.**

The collect-enabled action saves early health, runs the broad collector, then captures CPU/memory/descriptors/threads. The broad collector invokes `dmdt gs/gd/gc` without a deadline. If a display-management query blocks during the failure being investigated, later performance, process and mapping evidence is never reached. A nonzero collector result also prevents those later steps under shell error handling.

Recommended correction: capture independent process/resource evidence before optional display-service queries, isolate optional failures, and give spawned query children bounded execution with clear incomplete results. A deadline should stop only our own query child, not an OEM service. Retain the early-health directory even if later collection fails. A tiny health snapshot alone is not sufficient to exclude resource growth.

## Critical-path coverage and remaining limits

| Boundary inspected | Current protection | Remaining concern |
|---|---|---|
| Install/boot identity and hooks | Exact firmware identity/prologues, rollback and disabled installation | Constructor/patching is primarily a startup risk; no 10–15-minute expiry found in reviewed application paths. Existing compiled import/build checks are useful, not runtime proof. |
| Security/session replacement | Stop/join old receiver, retain matching session, continuous cipher state, teardown separate from main stream | A blocked OEM hook/CF/control call cannot safely be killed by our thread. Replug needs OEM lifecycle calls to progress. |
| Phone packet intake | Bounded bodies, partial-byte preservation, resync service during partial headers/bodies | Peer can remain connected but silent. Need source progress and real IDR evidence, not merely a live socket. |
| Video queue/output | 16 entries / 4 MiB; generation tickets; nonblocking sends; overflow detaches and re-primes | Inherited descriptor ownership and peer acknowledgment without usable video, described above. |
| Renderer framing/validation | Complete bounded AUs; parameter-set/IDR gate before first decode | A rejected AU or decoder return error starts cleanup/reconnect; do not infer how a proprietary error should be concealed. |
| NvSS output/decoder | Porsche type 0/output 0/layer 60; one application owner; independent 15-second progress watchdog | Decode success is not an independent physical-display acknowledgment. Visibility is requested every frame. Saved firmware checks existing output before allocation; no proven per-frame output leak. Driver leaks/blocked cleanup still possible. |
| Readiness/quiet video | Two slots, successful decode before first readiness, 500-ms heartbeat while holding the last image | Live heartbeats prove loop/session activity, not fresh phone frames or visible pixels. HMI cache age must be treated separately. |
| HMI reconciliation | Navigation eligibility, preserved raw/KDK mapping and listener, exception retry, blocked-phase evidence | Infinite OEM call/monitor blockage has no verified automatic recovery. Cached ready hazard reproduced above. |
| Supervisor | Kernel guard, owner/supervisor tracking, three total renderer launches and persistent budget | Replug does not restore an exhausted budget or restart a terminally exited supervisor in the same OEM owner. An unavailable endpoint can end startup after 20 seconds. These are intentional bounds, not proof of the fault that consumed them. |
| Logging/resources | Capped flight logs, small overwritten health files, finite resource collector | Other OEM/vendor allocations remain outside application counters; data must span the failure window. |

Prior checks remain valid: 10,000 queue lifecycles with balanced allocations, stable CF/descriptor counts across ordinary hook teardown cycles, and passing ASAN/UBSAN runtime/supervisor regressions. Those tests did not exercise child inheritance during socket ownership, indefinite stale HMI cache use, or a real vendor close failure.

## Online reports: what matches and what does not

- **Delayed RAM exhaustion:** a VW MHI2 MU1161 user reports a roughly 20-minute freeze, recovery only after reboot, and a 20-MB RAM disk filling with logs beside a 16-MB video ring. Our implementation has capped logs and no such disk video ring. It is a relevant failure class, not proof that our RAM filled. [MHI2-Carplay-Maps issue 48](https://github.com/omonob/VW-MHI2-Wireless-Carplay-Maps/issues/48).
- **Repeated control traffic:** AU37x release v1.1.3 removed a repeated route-guidance request that wireless adapters did not acknowledge; the maintainer reports resulting USB/CarPlay failure after several minutes. Our implementation does not implement that route-guidance subscription loop. Its keyframe policy must be evaluated separately. [AU37x changelog](https://github.com/chefranov/mhi2-au37x-carplay/blob/main/CHANGELOG.md).
- **Success is not a delivered keyframe:** an Audi MHI2Q field report says its Carlinkit adapter acknowledges forceKeyFrame but supplies no IDR, and a corrupt frame previously left the map stuck. Different platform/decoder path: its concealment/RESYNC implementation is not a drop-in NvSS fix. [MHI2Q issue 81](https://github.com/luka-dev/mib2q-carplay-rgi/issues/81).
- **Provider/ownership changes:** a related MHI2 project documents frozen last frames and distinguishes surviving stream-111 sessions, absent fresh AUs, missing config/IDR, and presentation ownership. This supports checking each boundary instead of treating every disappearance as a renderer crash. [Known issues](https://github.com/harman-f/mhi2_altscreen_carplay/blob/main/docs/findings/KNOWN_ISSUES.md).
- **Audi renderer/stock takeover:** the AU37x maintainer describes a prior reconnect renderer crash and a separate stock-navigation startup takeover. Their timing differs from this report. [Issue 15](https://github.com/chefranov/mhi2-au37x-carplay/issues/15).
- **OEM priority release:** AU37x issue 42 describes CarPlay not returning after reverse because a repeated parking message re-blocked its main-screen ownership. Our cluster implementation is different and does not install that parking patch; this is evidence that an ownership failure can survive healthy video processes, not a matching Porsche bug. [Issue 42](https://github.com/chefranov/mhi2-au37x-carplay/issues/42).

Audi therefore has related failure reports. None of these sources establishes an identical Porsche 10–15-minute failure, and absence of one is not a qualification test for MU1476.

## Evidence and disposition

New evidence is under `private/analysis/critical-path-audit-20261101/`:

- `socket_inheritance_probe.c`, `socket-inheritance.log`: actual port-helper spawn retention plus close-on-exec control.
- `socket_eof_probe.c`, `socket-eof.log`: connected-output EOF suppression plus close-on-exec control.
- `StaleReadinessProbe.java`, `hmi-stale-readiness.log`: Docker JVM verification against release JAR and exact saved Porsche interface on home; no vehicle calls.
- `resync_ack_probe.c`, `resync-ack.log`: 15-minute virtual-time control/resync comparison with ASAN/UBSAN.
- `static-analysis.json` and per-file logs: Clang analyzer over 15 native translation units under host configuration. Fourteen had no diagnostics. Runtime warnings were host getenv-path nullability and an unused initial stage value; neither establishes a target crash. A target-branch-only host analysis was rejected by the intentional QNX/32-bit ABI guards, so no target static-analysis pass is claimed.
- `AUDIT_RECORD.json`: source hashes and scope.

Production files and the ejected card remain unchanged. These newly identified hazards are **not patched in the card already taken for testing**. The first two deserve focused fixes with regression tests; control/cleanup/collector changes should be validated as a separate matched candidate. The missing physical image's original cause still needs failure-time health, process/resource evidence and the actual installed revision.
