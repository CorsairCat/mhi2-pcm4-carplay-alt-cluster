# Other causes of persistent takeover loss

Scope: review after the owner reported10–15minute loss of cluster takeover and
no recovery after phone unplug/replug. Current workspace is r8-menu20-recovery;
that candidate's code is not proof it was installed during the reported failure.
No new failure capture is available in this review. Rankings below express fit
to the symptom and code reachability, not measured probabilities.

## Ranked investigation

| Priority | Possibility | Why it fits / what would identify it | Latest recovery candidate |
|---|---|---|---|
| High | Renderer exits or blocks; retries later exhausted | Runtime disappears or watchdog fault appears; supervisor logs exits/attempt limit | Crash relaunches retained, independent15s stall watchdog added; total3launches remains |
| High on earlier builds | Java exception permanently latches takeover off | Renderer/frame progress can continue; HMI trace has exception before readiness stops | Exception retry fixed; explicit collision/interruption still permanent by design |
| Medium, newly identified gap | Stock navigation context differs from latest saved request | Fresh markers/decoding but current context72..77 differs from request.mapped | Still present: reconcile only takes when current==request.mapped |
| Medium, conditional on OEM process restart | New automatic supervisor loses race to previous lock | New dio_manager PID appears while prior supervisor/lock is retiring; renderer then absent | Still present: hook requests supervisor once; duplicate lock refusal has no retry |
| Medium | Receiver/command worker stops, stalls or loses111 setup/codec priming | Renderer listener may remain healthy but source stops; receiver-ended, command errors/timeouts or config/IDR reset events | Renderer watchdog does not repair every hook/source failure |
| Medium | Resource growth outside capped diagnostic logs | RAM/driver buffers/descriptors/threads rise over time; allocation/open errors or owner restart | Logging bounded, but vendor/other-process resource exhaustion not excluded |
| Conditional | HMI monitor blocked or watchdog interrupted | Java thread remains blocked on display-manager monitor/call, or explicit interruption latches stopped | Retrying thrown errors cannot recover a call that never returns |
| Lower absent matching evidence | Clock/mtime disagreement or persistent marker access failure | Both markers fresh at OS level but rejected by Java's timestamp/access rules | Two-slot publication prevents normal refresh gaps, not all clock/access failures |
| Conditional | OEM presentation/plane state changes | Decodes and valid readiness continue; display output/context no longer matches expected state | Native crash recovery alone cannot repair all OEM/cluster presentation changes |

### Additional Java context gap

`hmi/src/local/pcm4/ProjectionBridge.java` reconcile checks:

```
take = ready && navigation(request.mapped)
if (take && current == request.mapped) ... acquire projection ...
else if (!take && current == CONTEXT) ... restore ...
else return
```

For example, request.mapped=72/current=73 with valid readiness makes no switch.
Both are navigation contexts, but the exact-equality check prevents recovery.
This could occur if an asynchronous stock transition/readback bypasses or overtakes
the saved request. That scenario is not proven to occur on this PCM. A new phone
connection does not necessarily generate a new cluster page request, explaining
why phone reconnect alone would not necessarily clear it. The Audi gate accepts
navigation(current) more generally; Porsche raw/KDK replay, page priority and
collision guards still need to be respected in any adaptation.

### Additional owner-restart race

`native/pcm4_autostart.c` spawns one supervisor per initialization and waits for
it. `integration/supervisor.sh` creates an exclusive flat lock; any existing lock
causes exit2. Its old instance checks parent liveness once per second and may
spend longer cleaning a child. A newly restarted dio_manager can therefore spawn
its replacement supervisor before the old one releases the lock. There is no
retry of that refused launch in the current hook launcher. A supervisor crash
that leaves a stale lock can also block a replacement. This is a code-supported
ordering hazard, not proof the OEM owner restarted during the owner's test.
Do not remove a lock or kill a saved PID without establishing current ownership.

### Source-side failures

Receive-worker EOF/error closes its listener and ends the local video worker.
A genuinely new111 SETUP can recreate it; a UI reacquire alone does not.
`transfer()` can wait on a partially received phone packet while the worker's
normal resync loop is not being serviced. A blocked stock control dispatch can
also stop its command worker despite callback deadlines. Neither is a renderer
main-loop hang, so the new runtime watchdog does not cover it. Full unplug/replug
would ordinarily rebuild source state, making these a weaker explanation for
persistent failure unless teardown, dispatch or the owning process is also stuck.
Simple lack of new frames alone should hold the last picture on hold/perf/recovery
candidates, not release takeover.

## External reports checked

- The Audi MU1438 A4 guidance report describes a phone map being replaced by the
  Audi compass when route guidance starts; cancelling guidance restores it.
  This demonstrates an ownership/presentation failure class without proving a
  renderer crash. Its experimental InfoStates changes are not portable Porsche
  fixes and were not applied here.
  https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/issues/7
- A separate Audi MHI2 project reports startup stock-map fallback and a reconnect
  renderer crash. Its timing differs from this10–15minute failure; it is only
  supporting evidence that renderer lifetime and takeover transitions can fail
  separately.
  https://github.com/chefranov/mhi2-au37x-carplay/issues/15
- Related Tegra development documents provider/ownership, missing fresh AUs and
  config/IDR priming as distinct failure classes. Different implementation; not
  qualification of our behavior.
  https://github.com/harman-f/mhi2_altscreen_carplay/blob/main/docs/findings/KNOWN_ISSUES.md

## Evidence that separates the cases

Collect enabled evidence early and immediately after failure, before restart or
unplugging. Compare process PIDs and maps, source/decoded-frame progress, Java
readiness/exception/context events, both marker slots, supervisor attempts and
watchdog fault. CPU samples alone cannot identify a memory/descriptor leak;
compare repeated memory snapshots and resource counts over the failure window.

- No runtime: distinguish exhausted launches, missing supervisor and owner restart.
- Runtime present but source/decoded progress absent: inspect source session and
  whether the runtime main loop is progressing, versus blocked vendor decode.
- Decoding continues with fresh markers: investigate Java ownership/monitor and
  actual context/output state before blaming CPU or log capacity.
- Main-screen CarPlay/audio remain functional: a localized auxiliary/display
  failure becomes more plausible; it does not itself rule out resource pressure.

No source, binaries or SD package was changed by this investigation.
