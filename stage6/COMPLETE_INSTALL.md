# CarPlay cluster override installation

The GEM offers Install without PCM native UI, its options submenu, and
Install with PCM native UI. The native UI means the added CAR settings page;
both options include the CarPlay cluster override. Earlier stage menus are removed from this release. Old release archives,
vehicle logs, and recovery backups are preserved separately.

## Install without PCM native UI

1. Insert this runtime M.I.B. SD card and open GEM > Install_without_PCM_native_UI.
2. Select Install without PCM native UI. From stock, this installs all required startup wrappers,
   the Stage6 Java/storage addon, DB-aware native hook, renderer, shell supervisor,
   controls and verifier. It creates/verifies stock backups and exports recovery
   to SD. No Stage0–5 installation or DB test/migration step is required.
3. If an existing renderer cannot stop or its lock remains, the action refuses
   replacement: restart PCM and retry the install action. Do not remove a stale lock by hand.
4. After PASS, fully restart PCM, reconnect CarPlay, and open the cluster map.
   Automatic rendering is enabled for this next boot. Initial settings are
   migrated automatically only if the project DB profile does not exist.
   An existing profile, including an intentionally disabled override, is retained;
   use Options > Override ON if necessary.
5. Use the GEM options to set map/instructions, speed limit, ETA, turn-card
   placement (automatic/left/top/right), and safe area. APPLY custom.conf uses
   pcm4-tests/stage6/safe-area/custom.conf for calibration on the next connection.
   Existing geometry preferences survive upgrades; a fresh install selects the
   requested 240 x 360 safe area. This option does not add a CAR settings page.

## Install with PCM native UI

Use GEM > Install_with_PCM_native_UI > Install with PCM native UI, then fully restart PCM.
This works from stock or an identified earlier project installation, including
Stage6; it does not require installing Stage6 first. Open CAR vehicle settings
and select CarPlay settings. The Label renderer initialization fix is included.
The installed file set otherwise matches Stage6 except for the Stage7 Java JAR
and page-enable flag. No prior-test unlock gates are added.

## Restore stock from either menu

Select Revert everything to stock from either install menu. Both use the same full
recovery path, covering recognized Stage3/4/5/6/7 installs. It disables/stops
rendering, verifies the stock backups, restores the original dio_manager and
lsd.sh startup scripts, removes the addon JAR, and archives the remaining project
directory/preferences/binaries in the recovery backup. It preserves SD logs and
backups. Unknown binary edits or missing/unverified originals cause refusal.

After PASS, fully restart PCM to unload hooks already in memory. The action is
idempotent when the unit already matches stock. This reverses this project's
changes on MU1476; it does not downgrade firmware, uninstall M.I.B./AIO changes,
or undo unrelated vehicle modifications. Two project persistence keys remain
inert: the verified storage interface has no per-key delete operation. There is
no database-wide reset and no change to OEM user settings.

## Readiness and page fixes

The old renderer deleted/recreated alternating marker files after every decoded
frame. Java rejected zero file timestamps before reading contents. Returned logs
showed decoding continuing at about 20.75 fps while Java reported both timestamps
as zero and handed display ownership back to stock. The cause of those zero
metadata values has not been proven.

The new renderer rewrites one stable PID/timestamp file about every 500 ms.
Java can use its embedded timestamp when filesystem metadata is unavailable.
Incomplete reads cannot extend readiness beyond three seconds after the last
complete heartbeat. Disable is immediate; write failures retry without killing
video. Renderer and Java reader must be upgraded together, as either combined install action does.

Stage7's previous page construction called Label.setText before installing its
renderer. The saved OEM implementation dereferences that renderer, causing the
observed NullPointerException. The new JAR sets the renderer first. Offline
build/widget tests pass; actual vehicle rendering and sustained readiness still
need an on-car test. This release is not claimed vehicle validated.

Internal script names and payload folders retain stage6/stage7 for compatibility;
the GEM names describe the two installation choices. Install actions also enable
automatic startup; fully restart PCM after PASS.
