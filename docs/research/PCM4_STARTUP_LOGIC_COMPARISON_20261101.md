# Startup logic comparison after returned no-override test

The returned capture establishes that hooks and the phone source were working,
while automatic supervisor and renderer were absent at capture time. It does
not establish which startup branch failed. This review identifies concrete
branches consistent with that evidence, rather than assigning an unrecorded
vehicle errno.

## Actual startup paths

Reviewed Audi commit: `d5b51417185fa0afefe726fa2df82815693723fd`.
Saved sources: `private/analysis/mu1476-session-hooks/audi-reference-pinned.c`
and `private/analysis/audi-stage5-pinned/cluster_supervisor.sh`.

| Boundary | Reviewed Audi | Earlier PCM4 hold/recovery | Current PCM4 parity/layout121/stream-progress |
| --- | --- | --- | --- |
| Hook launch | Constructor calls spawnl when runtime mode is enabled; logs child/error | Constructor checks persistent autostart once; detached pthread calls posix_spawn | Same one-time gate and pthread/spawn path, with bounded replacement rules |
| Supervisor | Shell script | Shell script | Shell sets loader environment, then execs new native supervisor |
| Before starting renderer | Validate parent; owner/disable checks | Validate parent; exclusive flat lock; enabled/autostart/stop checks | Parse parent; create UDP guard socket; bind loopback19824; set CLOEXEC; check owner/enabled/autostart/stop/disable |
| Startup evidence | Hook logs spawn result | Shell opens lifecycle log after acquiring lock | Native opens lifecycle log only after all those new early checks |
| Renderer launches | At most three per shell run | At most three per shell run | At most three per OEM owner, including supervisor replacements, using a RAM journal |
| Phone reconnect after absent supervisor | Does not itself guarantee relaunch | No launch request in phone callbacks | No launch request in phone callbacks |

The native singleton/journal were added for stale-lock avoidance, overlap
prevention and restart-budget preservation. Those remain useful requirements.
Their presence does not prove the implementation executes correctly on QNX.
Removing them wholesale would reintroduce the earlier recovery hazards.

## Confirmed weaknesses

1. **Early supervisor failures are silent.** Socket creation, bind failures other
   than busy, and CLOEXEC failure return2 before opening the lifecycle log or
   writing health. Activation checks can return0 just as silently. Native loader
   and shell failures can also occur before any native diagnostic.
2. **Status2 combines transient startup failures with terminal configuration
   failures.** The hook retries busy75 up to20 times and abnormal exits up to2
   replacements. It never retries status2. A temporary network-service failure
   in that early guard path therefore ends automatic startup for that OEM owner
   even if the service becomes available moments later. Network unavailability
   at the actual vehicle launch time has NOT been established.
3. **The launch request is checked only once.** Autostart absent at constructor
   time means no request. Setting it later requires the documented PCM restart.
   Flags present in a later collection cannot establish the earlier gate result.
   There is no evidence that the user omitted a restart.
4. **Launcher diagnostics are missing from the collected evidence.** Thread,
   attribute, spawn and wait errors are either silent or written to OEM stderr.
   Unlike the reviewed Audi hook's spawn record, our hook trace does not record
   this boundary. A successful install/enable receipt only confirms preparation;
   it does not confirm supervisor or renderer startup.

No journal in the returned collection means there is no recorded consumed
renderer attempt. This is not evidence that the three-launch limit was reached.
The SD manual-worker state/stop file does not govern native automatic startup.
Likewise, HMI ready=false follows naturally from absent decoded readiness; this
capture supplies no reason to change navigation geometry, decoder output or
phone control requests to repair startup.

## Reproduction against unchanged production logic

Probe source and machine-readable results:
`private/analysis/startup-logic-review-20261101/probe.c` and `results.json`.
The probe includes the real native supervisor source with syscall wrappers;
only the selected syscall failure is injected. Host paths and ports are isolated.

| Injected condition | Exit | Renderer started | RAM diagnostic files |
| --- | --- | --- | --- |
| socket returns ENETDOWN | 2 | No | None |
| bind returns EADDRNOTAVAIL | 2 | No | None |
| fcntl returns EIO | 2 | No | None |
| autostart absent at activation check | 0 | No | None |
| Healthy control, renderer removes autostart then exits | 0 | Yes | Supervisor log, journal and health |

The existing launcher boundary tests also pass, including the assertion that
status2 ends after one spawn. This demonstrates reachability and diagnostic
ambiguity; it does not simulate the QNX loader or determine the vehicle errno.

## Which change introduced the startup difference?

Compared release source archives for hold, recovery, parity and stream-progress.
The change from shell-only supervision to the native pre-renderer guard occurred
in parity. The native supervisor, shell wrapper, control script and autostart
launcher are unchanged between parity and stream-progress. The latest stream
changes operate in phone transfer/resync code after hook initialization; the
constructor's launch block is unchanged. Source diffs are saved beside the probe.
The installed native supervisor's hash also matches parity/layout121.

Thus “after the latest change” identifies when the user observed the failure,
but does not isolate the last stream patch as its cause. The investigation
must include the earlier supervision replacement.

## Targeted correction design

- Publish the constructor's autostart decision and launcher phase/result in
  bounded collected diagnostics, preserving errno and not gating projection on
  successful logging.
- Record native supervisor entry and every early return with the syscall and
  error. Keep contender diagnostics separate from the active owner's log/health
  so a duplicate check cannot overwrite live evidence. Capture shell/loader
  failure evidence without permitting unbounded output.
- Distinguish verified transient guard/service failures from invalid arguments,
  disabled/stopped state, corrupt journal and exhausted budget. Give only the
  transient category a bounded startup retry, retaining singleton and per-owner
  renderer launch limits. Do not turn every status2 into an unlimited restart.
- Validate in the car that launch request, supervisor entry, renderer PID,
  decode and readiness all occur. Offline reachability tests and matching hashes
  alone cannot certify this startup correction.

This turn adds analysis artifacts only. Production source, compiled releases,
SD payloads, activation flags and recovery material remain unchanged. PATCH
remains mounted.
