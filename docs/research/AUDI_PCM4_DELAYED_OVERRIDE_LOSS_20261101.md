# Delayed override loss: upstream research

Owner reports menu20 takeover disappears after10–15minutes; unplug/replug does
not restore it. This report identifies recovery differences, not a confirmed cause.
The attached PATCH still has no failure-time capture beyond the previously archived
Stage4 hold run and Stage5 enable receipt. Installed revision/mode at failure is
not independently established by those files.

## Closest verified source differences

| Failure class | Audi MU1438 reference | Current PCM4 candidate |
|---|---|---|
| Java watchdog exception | ClusterGate catches the exception, logs it, waits500ms and continues its loop | ProjectionBridge sets `stopped=true`; subsequent marker checks remain disabled until HMI restarts |
| Renderer process exit | Supervisor waits and relaunches, maximum3 launches with2s delay | Same lifetime launch budget; also monitors enable/stop and owner while child lives |
| Decoder call never returns | No independent decoder-call kill deadline found | Process can remain alive, stop refreshing readiness, and evade supervisor exit detection |
| Local transport loss | Bounded3s frame retention/recovery; decoder is re-prepared as needed | Local session is closed and listener accepts a new one; two-slot readiness is withdrawn during reset |

The Java exception behavior is a concrete difference: phone reconnect does not
clear our static `stopped` latch. It is consistent with the reported inability to
recover, but the event must be confirmed by `watchdog exception=...` in the HMI
trace and process/marker evidence. Collision and explicit-disable decisions are
separate guards and must remain effective in any recovery change.

Audi sources reviewed (main views also compared with locally saved runtime and
supervisor pinned at d5b51417185fa0afefe726fa2df82815693723fd):
- https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/main/hmi/src/local/mu1438/ClusterGate.java
- https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/main/carplay/bin/cluster_supervisor.sh
- https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/main/carplay/src/native/cluster_runtime.c

The Audi project's README still lists extended reliability testing as pending.
No exact10–15minute matching report was found in the Audi-reference issues
reviewed. A working car implementation is not proof that every failure mode
recovers automatically.
https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto

## Similar delayed freeze in another Tegra MHI2 project

A first-party issue report for omonob/MHI2-Carplay-Maps describes a roughly20minute
freeze requiring reboot on VW MU1161. The reporter attributes it to diagnostic
logs filling a20MB RAM disk shared with a16MB video ring, and reports improvement
after redirecting those logs to /dev/null. This is different software/hardware
configuration and the report is not proof of our cause.
https://github.com/omonob/VW-MHI2-Wireless-Carplay-Maps/issues/48

Our data queue is capped at4MiB/16entries; we do not use that16MB file ring.
Native flight logs cap at262144bytes each, HMI trace at65536bytes. However,
automatic supervisor stdout/stderr append to `/tmp/pcm4-renderer-supervisor.log`
without a size cap, including vendor decoder output. That deserves measurement
and bounding; a size cap on the separate numeric flight logs does not bound it.
The saved manual-worker output mainly contains shell tracing and startup vendor
messages; it does not establish automatic supervisor log growth over15minutes.
QNX /tmp is shared-memory backed, unlike the reported project's fixed /ramdisk.
The previous `df /tmp` section contains no usable space reading, so it cannot
exclude resource exhaustion. Process information, memory and actual object sizes
are needed at failure.

## Diagnosis required at the failure

Before restarting, stopping workers or unplugging the phone, collect enabled
evidence. Inspect renderer/supervisor/J9/dio_manager process presence, supervisor
exit statuses/attempt limit, Java exception/readiness events, last runtime event,
source progress/EOF, readiness slots and CPU snapshots. Also measure RAM and
supervisor-log size; existing capture is not a continuous memory-growth test.

Priorities suggested by source review: distinguish retryable Java bridge errors
from permanent collision/disable state, bound supervisor/vendor log output, and
capture decoder progress separately from process existence. Increasing restarts
alone would not cure a stuck decoder or permanently disabled Java bridge.
No implementation or SD payload was changed by this research. Use SSH alias
`home` for subsequent builds as newly instructed by the owner.
