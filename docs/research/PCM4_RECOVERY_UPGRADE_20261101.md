# menu20 recovery build and binary upgrade

Release: **r8-menu20-recovery**, replacing r8-menu20-perf/hold as the diagnostic
candidate. This addresses recovery gaps found in code. The cause of the reported
10–15minute disappearance has not been established by failure-time logs.

## Changes

- Java watchdog catches bridge exceptions, logs them, pauses500ms and retries,
  following Audi's recovery behavior. It never clears collision or explicit
  interruption guards. File-based disable and non-navigation page priority remain.
- A dedicated native thread requires main-loop progress within15seconds. It does
  not require new video frames, so a quiet/static picture still holds indefinitely.
  A stuck bind, open, decode/feed or close path records a fault and exits **only
  the renderer process** with status70. It does not signal or restart OEM services.
- The supervisor can then restart the renderer under its existing three-launch
  per-boot limit, with2seconds between attempts. Expect roughly15–20seconds for
  a hung renderer to exit and relaunch, plus decoder/phone resynchronization time.
  Three launches exhausted still requires PCM restart; persistent faults are not
  retried indefinitely. Manual Stage4 has no automatic process restart.
- Automatic supervisor output is lifecycle-only, overwritten at each unique
  supervisor start, and limited by the three-launch policy. Renderer/vendor
  stdout/stderr is discarded in automatic mode. Numeric RAM flight logs remain
  capped at256KiB each; Java trace at64KiB. Decode performance records remain.
- Latest watchdog fault is separately saved to `/tmp/pcm4-runtime-fault.txt`
  (under192bytes), even if the flight log has filled. Collection preserves it.
  It can describe a previous renderer PID after a successful automatic restart.
- Native builds now use SSH alias `home` by default (`PCM4_BUILD_HOST` overrides).

Fault phase codes:1=library bind/startup,2=main select/idle/tick,3=display open/init,
4=socket feed/parser/decode,5=session cleanup,6=final shutdown. Phase4 identifies
where progress stopped; it does not uniquely identify the vendor decoder.

A watchdog exit deliberately skips potentially blocked vendor cleanup. OS process
teardown closes its resources; actual decoder/driver recovery still needs vehicle
validation. A stuck supervisor itself, dead OEM owner, CPU starvation severe enough
to prevent watchdog scheduling, or kernel/driver failure is not cured by this
renderer-only mechanism. Failed session/setup or missing source video is diagnosed
separately. This is not a claim that all delayed failures are now fixed.

## Validation

All native stages rebuilt in the QNX6.5 Docker toolchain through `ssh home`.
Java addon rebuilt for class version48 (Java1.4) using the exact converted Porsche
interfaces. JVM verification tests inject two transient display exceptions and
require automatic takeover recovery, while collision, disable, heartbeat expiry,
raw/KDK replay and page-priority tests still pass.
Host renderer tests inject a decoder that never returns: the independent watchdog
exits70 and records phase4, while a quiet source survives several watchdog periods.
The shortened timeout is host-test-only; the target timeout is fixed15seconds.
Supervisor tests inject repeated vendor output and exit70, verify output suppression,
three launches and bounded lifecycle output; stop/duplicate/loader tests retained.
Saved-vehicle ELF import checks and installer rollback/restore tests are recorded
alongside the build. No on-car recovery/long-session result is claimed for this build.

## Upgrade using PATCH (exact order)

This updates the native runtime, supervisor and Java addon as a matched set. The
existing installer verifies original and installed hashes and preserves recovery
receipts, so use its restore/reinstall flow rather than copying individual live
files over an existing installation. No firmware update/SWDL is involved.

1. Insert the updated PATCH card with the phone unplugged. If the current failure
   is still present, run **Stage4 - collect enabled evidence** before restarting.
2. Select **Stage5 - STOP automatic renderer / release**. Restart PCM manually.
   This clears a hung old renderer and volatile locks with automatic mode disabled.
3. Select **Stage5 - RESTORE originals (UNINSTALL)**. Require exit0, then restart
   PCM manually. Recovery backups and logs remain on the card.
4. Run **COMMAND CHECK**, then **Stage0 - native mock tests**. Require success.
5. Run **Stage3 - read-only installation preflight**, then **BACKUP originals to SD
   (before installing)** and **VERIFY saved recovery backup**. Require success.
6. Run **Stage3 - INSTALL DISABLED (app RW then RO)**, then **Stage3 - J9 loading
   probe**. Require success. Installation exports its recovery copy to the SD;
   retain the original backups and copy the new export to the computer.
7. Select **Stage4 - ENABLE, then manually restart PCM**, then restart PCM.
8. Select **Stage5 - AUTO renderer, then restart PCM**, then restart PCM again.
   Do not select **Stage4 - START renderer** in automatic mode. The intervening
   enabled boot in step7 loads the new HMI and declares context900 before AUTO's
   integrated-context check.
9. Connect the phone and confirm cluster video. Test beyond the previous failure
   window (at least20minutes), including a static map and unplug/replug. Run
   **Stage4 - collect enabled evidence** while operating, and again immediately if
   takeover disappears, before stopping/unplugging/restarting.

Stop the sequence on an error and retain its result log. If restore refuses a
changed identity or missing backup, keep those files intact for review.

Only copying the updated SD payload does not replace the binaries inside PCM.
The automatic installation continues without SD after successful validation; SD
is needed to run these menu actions and save evidence.
