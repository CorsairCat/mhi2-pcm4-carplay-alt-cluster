# Stage5 return and Audi-style performance tracking

Candidate: `r8-menu20-perf`, based on `r8-menu20-hold`.

The owner reports Stage5 automatic operation verified. The returned card records
`stage5-enable exit=0`, with context900/layer60 checked and automatic startup
flag written. There is no saved enabled collection after that action. Therefore
Stage5 is **owner verified**, while independent post-reboot process/owner proof
still needs a collection from the automatic boot. Stage5 remains unlocked.

## Returned evidence

Archived 234 files, with source/copy SHA256 verification, under
`private/vehicle-diagnostics/20261101-stage5-hold-return/` (including recovery files).
The latest capture is `logs/19700101-000211-3350655-enabled-collection/`.

- Manual renderer PID1945724: listening at51.139; client65.842; display opened66.093.
- Decoded-frame checkpoint1300 at128.183, one local session, no reconnect/end/error recorded.
- HMI readiness became true67.503 and context900 read back67.509; no false readiness or stock return recorded in this capture.
- Source300..1300:20.10 AU/s; decoder checkpoints300..1300:20.05 frames/s. The similar average rates do not show a progressively growing renderer backlog.
- Matching source/renderer counter checkpoints are30..179ms apart. These are coarse log checkpoints, **not** a measurement of physical display latency, and depend on counters remaining aligned.
- Source1400 is logged133.932, after the runtime trace's final1300 checkpoint. Collection copies files sequentially; this does not establish100 dropped frames.
- `suggest-ui` sometimes returns-6714 while video keeps progressing. This is not proof of CPU/GPU overload; retained for correlation.
- CPU usage, GPU utilization and decode duration were not recorded by that build. No utilization percentage or thermal/headroom claim can be made retrospectively.

## Audi comparison

Pinned Audi source, commit `d5b51417185fa0afefe726fa2df82815693723fd`,
`carplay/src/native/cluster_runtime.c`, times `NvSSVideoDecode` with a monotonic
clock and logs first frame/every120 frames: frame count, bytes, last decodeMs,
worstMs. It does not expose a GPU utilization counter. Our timing follows this
pattern at the equivalent decode boundary, with microsecond resolution and
additional cumulative total and calls over33333us. Failed calls are included as
**calls**, not successful frames; existing readiness frame counts remain separate.
Two clock reads per decode; three numeric records first/every120 calls, on error,
and aggregate records on session end. Existing bounded262144-byte RAM trace is
used; capture soon after a test because a full trace stops accepting records.
No timing counter gates ownership, changes idle handling, or changes decoder input.

Primary reference:
https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/d5b51417185fa0afefe726fa2df82815693723fd/carplay/src/native/cluster_runtime.c

A related Tegra MHI2 implementation reports frozen frames/provider switching,
source EOF/TEARDOWN, and duplicate supervisors. These are similar symptoms and
failure classes, not confirmation of CPU/GPU saturation in Audi or Porsche:
https://github.com/harman-f/mhi2_altscreen_carplay/blob/main/docs/findings/KNOWN_ISSUES.md

## New capture and interpretation

Use **collect enabled evidence** while live video is visible (manual or Stage5).
It adds five process CPU snapshots at two-second spacing (~8s plus query time),
using the target `pidin` and our monotonic helper. It does not leave a monitor
running. It saves raw counters, errors, scan timestamps and relevant thread states
under `performance/`. Only this action runs CPU polling; decode timing is active
whenever the renderer decodes. No driver/clock/power configuration is written.

Analyze on the computer:

```
python3 tools/analyze_pcm4_performance.py /path/to/enabled-collection/performance
```

100% means one CPU; a multithreaded process may exceed100%. Process CPU excludes
children. QNX counters are sampled/rounded, and process scans are sequential;
scan widths are reported. Missing/restarted processes are excluded. Unsupported
or empty counters cause an incomplete result rather than an invented percentage.
Run an equivalent stock/disabled workload for comparative overhead if necessary.
The collection itself has some observer load; it is not a controlled benchmark.

QNX counter definitions:
https://www.qnx.com/developers/docs/6.5.0SP1.update/com.qnx.doc.neutrino_utilities/p/pidin.html

Runtime events in `pcm4-runtime.log`:

| Event | a | b |
|---|---|---|
| perf-decode-last-us-bytes | latest decode-call wall microseconds | compressed bytes |
| perf-decode-calls-total-us | calls measured | cumulative wall microseconds |
| perf-decode-worst-us-over-33333 | worst wall microseconds | calls exceeding33333us |

Average decode-call wall time = total/calls. More than33.333ms repeatedly can
indicate decoder throughput pressure for a30fps workload. An occasional long
call alone is not proof of overload; calls can wait for scheduling/vendor buffers.
Lower source FPS on a static map is not independently a fault. Correlate source
progress, decode progress, CPU intervals, reconnects and observed UI/audio behavior.
GPU utilization remains **UNAVAILABLE**: no verified read-only counter was found
in saved MU1476 firmware. Graphics-driver CPU and hardware decode wall time are
not GPU busy percentage. Hardware video decode may use a separate engine.

## Installing this diagnostic candidate

The SD update alone does not change an installed Stage5 renderer. Preserve the
verified recovery backup. Disconnect phone, stop/disable Stage5 and manual workers,
then use the shared restore and restart before the normal preflight/backup/verify/
install-disabled/J9-probe sequence. Enable Stage4 and restart for a brief live-video
check. Stop/disable manual mode, enable the candidate again, select Stage5 AUTO,
and restart. Do not start the manual renderer in automatic mode.
After automatic video starts, select collect enabled evidence and return the SD.
Do not restore/reinstall solely to inspect existing logs.
