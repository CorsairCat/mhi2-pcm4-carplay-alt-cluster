# r8-menu20-parity: recovery implementation and later upgrade

This candidate implements the remaining navigation reconciliation, supervisor
handoff and health collection work from the Audi flow comparison. No vehicle
test has been performed for it, and none is requested today. The SD is to remain
mounted. The cause of the owner's earlier10–15minute failure remains unconfirmed.

## Implemented

- Reacquire projection from any eligible navigation context72–77 when readiness
  and the latest navigation request permit it. Preserve Porsche raw/KDK mapping,
  original listener, current non-navigation page priority and collision guards.
- New native supervisor with kernel-owned loopback singleton, bounded busy
  handoff, bounded abnormal supervisor replacement and persistent write-ahead
  renderer launch budget for the same OEM owner. Three launches total; restarting
  the supervisor does not reset it. Malformed journals fail closed.
- Actual runtime independently follows its supervisor parent as well as the OEM
  owner. A new supervisor waits for previous renderer cleanup without killing
  a saved PID or consuming attempts while the endpoint remains occupied.
- Retain15second isolated renderer watchdog, Java exception retry, static-picture
  hold, two-slot readiness, permitted phone ports and bounded automatic logging.
- Latest health snapshots for receiver/commands, output queue, renderer,
  supervisor and Java context. Each is under2KiB; ordinary refresh about1second.
  Captures contain source/config/IDR/queue/delivery/decode state, last progress,
  requested/current context, owner identities and restart budget. No secrets or
  video. A missing END1 means an incomplete snapshot; timestamps/processes must
  be checked before comparing counters. Native and Java clocks differ.
- Collect enabled evidence takes early and late snapshots, plus finite CPU,
  memory, descriptor and thread samples. There is no background resource poller.
  GPU utilization remains unavailable; decoder wall time is not GPU utilization.

UDP127.0.0.1:19824 is reserved only inside the PCM as supervisor ownership; it is
not a new phone-facing stream port. No firewall rules are changed. Source/UI
stalls are exposed by health state and existing bounded keyframe resynchronization;
no fabricated SETUP/security state or forced OEM-service restart is added.

## Expectations and limits

Recoverable renderer failures get bounded attempts. A static map does not release
stock navigation. Other cluster pages retain priority. A supervisor crash can
recover without a stale-file lock, provided the launcher/owner are alive and the
remaining budget and driver permit recovery. Actual EOF still closes its session;
this does not add Audi's three-second EOF surface retention policy.

An indefinitely blocked OEM control call, Java/OEM monitor or kernel/driver
failure is not guaranteed recoverable. Do not increase restart counts to mask a
persistent fault. The new health state makes those cases distinguishable when
collecting logs. No on-car soak or driver recovery claim is made.

## Offline validation completed

- Every native stage rebuilt with the QNX6.5 Docker toolchain on SSH home.
- Native source hashes compared with the build machine; exact match.
- Saved-PCM libc/libsocket import gates passed for supervisor, runtime, hook,
  helper and hook mock. Static imports are not proof of hardware recovery.
- Java1.4 addon rebuilt and verified against the actual Porsche interface:
  contexts73/77 reacquire, other pages win, latest request/raw mapping/listener,
  disable, collision, expiry, transient exceptions and bounded health pass.
- Ten native supervisor lifecycle tests,19 GEM tests, two health tests, two
  performance tests and the collector test pass.
- ASAN/UBSAN runtime/hook suite passes, including actual supervisor SIGKILL →
  renderer cleanup → replacement supervisor → decoded video. A subsequent hung
  decoder exits70; the third attempt exhausts the persistent renderer budget.
- Installer tests pass for guarded install, rollback, export, interrupted restore,
  idempotent restore and actual historical r4/r5 backups.

No30–60minute car soak, physical presentation or target driver crash recovery
was tested. The current installation on the PCM has not been changed by updating
the SD. For later testing, collect early, around10minutes, and immediately at any
failure before unplugging/rebooting. Include static/changing maps, route
start/cancel, other cluster pages and phone reconnect. Stop on an upgrade error.

## Upgrade using PATCH (exact order)

This updates the native runtime, native supervisor, hook, wrapper and Java addon as a matched set. The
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
   window (30–60minutes), including a static map and unplug/replug. Run
   **Stage4 - collect enabled evidence** while operating, and again immediately if
   takeover disappears, before stopping/unplugging/restarting.

Stop the sequence on an error and retain its result log. If restore refuses a
changed identity or missing backup, keep those files intact for review.

Only copying the updated SD payload does not replace the binaries inside PCM.
The automatic installation continues without SD after successful validation; SD
is needed to run these menu actions and save evidence.
