# Delayed-loss follow-up: r8-menu20-stream-progress

## What absence of the stock map establishes

The Java bridge checks readiness every 200 ms when it can run. Markers older
than 3 seconds are rejected. With no fresh readiness, current projection context
900 is restored through the latest saved stock request. This is not necessarily
a stock map if the latest requested page is different.

Thus a persistent blank/frozen area without stock restoration makes blocked HMI
reconciliation or presentation/driver state important candidates. It does not
prove the renderer is alive: rapid recovery can hide a transition, stale driver
content may persist, and an unresponsive display manager may prevent release.
The exact failure display has not yet been clarified. No new failure-time capture
was available for this review, so the original cause remains unconfirmed.

## Concrete fix

The phone receiver previously serviced its keyframe-resynchronization timer only
between complete packets. A fragmented header or body could hold that timer
indefinitely, even though the receiver thread was still alive. It now services
the unchanged bounded Audi resync policy while waiting for more bytes.

Partial bytes remain buffered; AES advances only when the complete encrypted
body is available. No read timeout disconnects a legitimately quiet phone. The
change does not fabricate a session, alter ports or reset keyframe retry epochs.

Regression tests stall both a header and an encrypted body after valid video,
verify a bounded keyframe request during each stall, finish the original packet,
and verify video delivery without reconnecting. Existing long quiet-header,
backpressure, teardown, reconnect and allocation-failure tests also pass.

## HMI blocking evidence

The bounded HMI snapshot now records waiting-manager-lock, reading-context,
switching-context, reading-switch-result and switch-complete. A stalled snapshot
can distinguish waiting for the OEM monitor from blocking inside a call. Tests
deliberately hold the monitor and block a context read, verify these phases, then
release them and verify normal operation. This is diagnostic improvement, not
automatic recovery of an indefinitely blocked OEM method. No competing worker
threads are created to bypass display-manager synchronization.

## Remaining failures and safe response

| Failure | Current protection / response | Remaining limit |
| --- | --- | --- |
| Renderer exit or blocked vendor call | Existing isolated watchdog and bounded supervisor relaunch | Driver resources may not reopen after process exit |
| Three launches exhausted | Preserve fault and stop retrying; manual PCM restart for recovery | Raising the limit does not fix the triggering fault |
| OEM control dispatch never returns | Existing serialized worker, bounded callback transactions, health evidence | Callback timeout cannot cancel an in-process OEM call safely |
| OEM display manager blocks | New phase evidence; manual PCM restart if persistent | Do not kill its thread, bypass its monitor or spawn duplicate switch workers |
| Decode/context healthy but no physical image | Collect evidence before restart; investigate OEM plane/output state | No verified rebind/redeclare operation is known to repair this safely |
| Vendor memory/descriptor/buffer growth | Existing finite resource capture, capped logs and bounded queues | Identify the growing owner/resource before choosing a specific cleanup fix |

No OEM process killing, driver resets, speculative display reinitialization,
increased restart budget or firewall edits were introduced. The circle layout
remains provisional 121 x 121 mm, 448 x 448 input and safe area (74,74,300,300),
without a separate rgSafeArea. No vehicle test was performed.

## Delivery and validation

All native targets rebuilt on SSH home in the existing QNX Docker toolchain.
Updated native regression suite passes with ASAN/UBSAN. The hook passes the
saved-vehicle libc/libsocket import gate. HMI rebuilt as Java 1.4 and tested
against the actual Porsche interface, including monitor/read blocking tests.
Evidence is retained in private/releases/r8-menu20-stream-progress-build/.

Use the matched Stage5 restore/reinstall procedure in
PCM4_PARITY_UPGRADE_20261101.md with the new candidate payload. Updating the SD
does not replace the currently running PCM hook or Java classes.
