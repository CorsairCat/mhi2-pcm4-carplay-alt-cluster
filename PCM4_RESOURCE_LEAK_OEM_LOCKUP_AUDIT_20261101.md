# Resource ownership and OEM lockup audit — 2026-11-01

Scope: current r8-menu20-stream-progress source. Offline inspection and synthetic host execution; no vehicle run, firmware change, SD write, or SD eject in this audit. An installed older Stage5 build does not acquire the latest protections merely because the card was updated.

## Conclusion

No confirmed unbounded resource leak was found in the reviewed application paths. This is not proof that the proprietary NvSS/NvMedia driver or OEM HMI cannot leak or deadlock. The previously observed loss after 10–15 minutes remains unexplained by measured vehicle evidence.

## Ownership findings

| Resource | Current ownership/cleanup | Remaining uncertainty |
|---|---|---|
| Encoded video queue | At most 16 allocations and 4 MiB of allocated payload; fully sent entries are freed. End, detach, overflow, invalid config, and allocation failure clear the queue. | Allocator high-water RSS can stay elevated after free; that alone is not a leak. |
| Phone packet buffer | One 8 MiB allocation per receiver worker, freed on worker exit. Old worker joined before replacement. | This is a real fixed memory cost in the OEM process, even when packets are small. |
| Renderer buffers | AU buffer of 2 MiB + 4096 bytes and 512000-byte scratch allocated once, reused across connections, freed on normal process exit. | Vendor decoder surfaces and driver allocations are outside these counters. |
| Sockets/threads | Phone and output sockets closed on cleanup; receiver and output threads joined before replacement. One detached command worker per OEM process; one Java worker. | A stuck OEM dispatch blocks its single worker indefinitely; no replacement thread storm is created. |
| Session references | CF clones and temporary keys released; teardown/security replacement releases session ownership. Dispatcher takes a separate reference across the actual OEM call. | An OEM call that never returns retains its local session reference indefinitely. Cancellation releases the queue owner's reference, not an object still in use by OEM. This is bounded retention and lost progress, rather than repeated unbounded accumulation in our adapter. |
| Java | Only the latest request retained; streams closed in finally blocks; ThreadLocal cleared in finally after switching returns. | A blocked OEM call retains its stack/request and can hold the display-manager monitor. If it never returns, finally cannot run. |
| Logs/health | Native flight logs stop appending near 256 KiB per file; Java trace near 64 KiB. Health files overwrite fixed paths. File descriptors closed after writes. | Native cap checks can overshoot by a small number of concurrent records. Explicit SD evidence collections accumulate separately; they are not RAM runtime logs. |
| Vendor display | Open/configure failures call close; reconnect closes previous handle. Library loaded once per renderer and unloaded at exit. | Close failures are not proof of cleanup: application handle is cleared and runtime currently does not act on the close return code. Driver cleanup after process death remains unverified on hardware. |

The external projection path sends a visibility command after every successful decoded frame. Saved MU1476 disassembly shows the enable handler checks for an existing output before creating one (0x70c4–0x70cc), then creates only on the absent-output branch (0x7148). Bind failure destroys the new output (0x71a8–0x71b4). This argues against a fresh output being leaked per frame. It does not prove that every internal command/reply or failed driver path releases resources. No production visibility behavior was changed on this inference.

## Offline validation completed

- Added explicit queue allocation/free accounting to `tests/test_pcm4_audi_core.c`: 10,000 lifecycles plus independent byte-budget overflow; 160,020 balanced allocations across the whole queue test, observed peak 3,145,740 bytes, zero outstanding allocations after every cycle. Exercises drain, end, detach, queue overflow and invalid configuration. ASAN/UBSAN enabled.
- Added descriptor and live CF-object baseline assertions to the existing 100 setup/teardown cycles in `tests/test_pcm4_hook.c`. Descriptors below FD_SETSIZE remain stable; these are the descriptor numbers the hook accepts. Full synthetic CF teardown ends with zero live objects.
- Full `tools/test_pcm4_runtime.sh` passed: command references/cancellation, receiver and renderer reconnect, owner death, watchdog, supervisor restart budget, malformed input and related regressions. Extended hook test rerun separately after adding the new descriptor assertions.

Evidence: `private/analysis/resource-leak-audit-20261101/{queue-test.log,hook-tests.log,runtime-tests.log}`. ASAN/UBSAN checks do not constitute a LeakSanitizer or vehicle driver leak test. These host mocks do not execute proprietary firmware or measure vehicle GPU resources.

## Recovery boundaries

| Failure | Existing response | Limit |
|---|---|---|
| Renderer crash | Supervisor can relaunch within its budget; readiness expires for HMI fallback if HMI remains responsive. | Three total launches per OEM-owner lifetime, including the first launch. Replug does not reset that budget. |
| Renderer main thread stuck in vendor call | Independent 15-second progress watchdog exits the isolated process with status 70; bounded supervisor can relaunch. | Requires watchdog scheduling and process exit to work; cannot guarantee kernel/driver resource recovery. |
| OEM command dispatch never returns | Lifecycle callers remain able to cancel/update local ownership; single worker limits exposure. Source health records dispatching/inflight state. | Completion timeout is evaluated by that same command worker and cannot interrupt a dispatch call that never returns. No safe automatic OEM-thread cancellation implemented. |
| HMI monitor/get/switch call blocked | Phase record identifies waiting-manager-lock, reading-context, switching-context or reading-switch-result. | Stale readiness alone cannot restore stock while that worker is blocked. No safe automatic forced monitor release or OEM-thread termination. |
| Shared driver/OEM service lockup | Bound restart attempts rather than loop indefinitely; preserve failure evidence. | No verified safe service/driver reset. Manual PCM restart is the current recovery path, not a guarantee against every possible driver failure. |

The next useful evidence is resource snapshots near initial operation, before the previous failure window, and after failure: renderer, dio_manager, j9 and devg-nvrm memory/descriptors/threads, plus current source/runtime/HMI health and supervisor status. Existing finite `controlled-test/performance.sh` captures these resource classes; compare captures over time. Its short CPU sample alone cannot exclude a 15-minute leak. Rising driver memory, rising OEM heap, increasing descriptors and a fixed blocked phase are different diagnoses and require different fixes. Do not automatically restart OEM services based only on CPU or RSS thresholds.

## Audi evidence

Absence of an identical report is not evidence of immunity. Different firmware, HMI synchronization, display routing, workloads and report coverage matter even with a shared transport core.

- [chefranov issue 15](https://github.com/chefranov/mhi2-au37x-carplay/issues/15): maintainer describes an earlier reconnect renderer crash fixed in October; the reported remaining startup stock-map takeover is a separate issue. Neither establishes our delayed failure's cause.
- [aberbic issue 7](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/issues/7): guidance-triggered replacement by the Audi compass. This demonstrates an Audi override-loss report, not a proven memory leak or OEM deadlock.

No matching persistent 10–15-minute lockup was established from these reports. Audi success supports reusing validated transport/lifecycle behavior; it does not validate Porsche-specific vendor cleanup or prove a lockup cannot happen.

## Follow-up: broader critical-path audit

The subsequent `PCM4_CRITICAL_PATH_AUDIT_20261101.md` reproduces two additional hazards outside the ordinary teardown/resource-count tests above: inherited socket ownership across spawn, and stale cached HMI readiness while the polling worker is blocked. It also distinguishes rate-bounded keyframe resync from a total attempt limit and documents ignored vendor close errors and incomplete failure-collection paths. No unbounded application allocation leak or original vehicle failure cause is thereby proven. The ejected stream-progress card has not been changed by that follow-up.
