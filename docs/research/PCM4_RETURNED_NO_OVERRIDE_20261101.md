# Returned SD: override absent, 2026-11-01

Evidence backup: `private/analysis/returned-no-override-20261101/`.
Primary collection: `logs/19700101-000115-2142332-enabled-collection/`.
Card payload audit: all 286 checked files match the stream-progress release.
Installed identity checks: all nine reported integration files pass.

## Findings

The hook initialized all seven entries. Phone type111 setup, showUI and
forceKeyFrame commands completed. Video configuration was accepted and more
than 1,200 source access units arrived. At early and late health snapshots,
the renderer connection was absent and delivered access units remained zero.

There was no supervisor or projection runtime in the process capture. Runtime
health, supervisor health, supervisor log, attempt journal and readiness marker
were absent. HMI reported ready=false and stayed on stock context72. Both
persistent enabled/autostart flags existed at collection time; volatile stop
and disable flags were absent. The SD state/stop marker controls manual workers,
not native automatic supervision.

This establishes a failure before renderer operation, rather than evidence of
a decoder stall or an HMI ownership conflict. There is no recorded renderer
launch attempt; a brief early supervisor exit cannot be excluded.

## What remains unknown

The hook checks autostart once, during initialization. Its launcher currently
reports thread/spawn/wait errors only to OEM stderr, not the collected hook log.
The native supervisor also has early returns before opening its lifecycle log:
argument validation, guard socket creation/binding, descriptor setup and
activation checks. These paths cannot be distinguished from the returned data.
Flags present at collection do not prove they were present at constructor time.
Do not infer missed restart or a particular QNX error from this evidence.

Static target import validation passes for the installed native supervisor,
using saved MU1476 libc and socket libraries. This does not verify execution.
The supervisor SHA256 is unchanged between parity, layout121 and stream-progress:
`acb693518535bd2b254e0a51fdda72cc69fad5ebc6a6fbe587aa14bb80c4fa7f`.
Consequently this capture does not establish that the latest stream changes
caused the absent startup.

## Next diagnostic requirement

Capture the autostart gate result, pthread and spawn return codes, child PID,
wait result and terminal status in bounded collected diagnostics. Capture shell
loader errors and native supervisor early failures as well. Preserve current
singleton, owner checks and lifetime attempt limits. Do not declare the startup
fault fixed merely by adding those diagnostics. A vehicle run is needed to
identify the failing boundary and validate its correction.

No production source, binaries, card payloads or activation settings were
changed during this returned-log review. PATCH remains mounted. Existing logs
and recovery backups are retained.
