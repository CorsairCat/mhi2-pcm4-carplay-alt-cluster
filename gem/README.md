> Current SD workflow: [Install with or without PCM native UI](../wired/installer/COMPLETE_INSTALL.md).
> The staged instructions below document the earlier development workflow.

Current live speed-limit, ETA and turn-card placement actions: see PCM4_CLUSTER_OPTIONS_20261101.md.

Current cluster content selector: see PCM4_CLUSTER_VIEW_20261101.md in the release. GEM PCM4_Cluster_View offers combined, map only and instruction card only, persisted with live showUI/keyframe after the matched binary upgrade.

# Menu14 Stage4 diagnostic capture

The returned J9 probe passed on QNX. Stage4 verified context900=[60] and launched
a renderer worker. The worker file was empty with its lock still present; the
collection showed context72, no displayable60, and captured no readiness record.
This does not prove renderer liveness or successful phone-stream negotiation.

Menu14 adds pidin ar, pidin -p <process> mem for dio_manager, the renderer and j9,
explicit enabled/disable/readiness/worker flags, and installed-payload identity
checks to collect-enabled. Failed diagnostics are recorded explicitly; collection
exit0 is not a Stage4 pass. No processes are signalled or restarted, no stale
lock is cleared, and no installed/candidate/recovery member is changed.

Reinsert PATCH and collect Stage4 evidence while the wired iPhone is connected,
CarPlay navigation is running and the cluster navigation page is selected. Do
not start a second renderer while its existing worker lock is present. Collect
is allowed with that lock. Then use STOP tests / DISABLE and wait for worker
completion before removing the card. If a restart has left the lock stale,
retain it for review; a saved PID is not permission to kill a process.

# Menu13 J9 probe environment correction

Stage2 visibility/restoration passed on the PCM. Stage3 preflight, backup,
verification and disabled installation passed. The next probe exited1 before
Java startup: ldd:FATAL: Could not load library libj9vm23.so. The normal MIFS
contains that library under /ifs/jre/bin. Factory lsd.sh includes JAVA_HOME/bin
in LD_LIBRARY_PATH; the GEM native-test environment did not.

Menu13 gives only the probe child JAVA_HOME=/ifs/jre and adds its bin directory,
HMI graphics and lsd directories to the inherited library search path. It then
calls the already-installed control.sh probe. Installed files, the candidate
manifest and recovery files stay identical, so no reinstall or repair is needed.
Both recovery backups have been copied to the Mac and verified. Run only Stage3
J9 loading probe again, then return logs for review before Stage4. The QNX J9
process still needs on-car validation; host JVM tests do not establish it.

# Menu12 display-control correction

Menu11's three returned context tests all exited2 before renderer startup:
`sc 1 900` returned0 but `gs` still showed context72. The `gs` labels are vector
indices: libdmdt_core prints the incrementing loop counter at0x5598, rather than
an internal display identifier. The factory Porsche Java mapping routes terminal1
to internal display4. Menu12 uses `sc 4 900` and `sc 4 <captured-stock>` while
continuing to observe the second listed display's context and main-display state.
NvSS output0 remains unchanged: its previous vendor log created448x448 CLILCD.
This is the corrected factory control-ID candidate; readback and visible pixels
still require the next car test. No automatic fallback cycles through outputs or
display IDs. The existing Java path already uses the factory terminal mapping.

# PCM4 GEM stage menu

`r7-menu11` adds the missing display-manager context step to Stage2. The returned
menu10 workers both completed with exit0 and created 448x448 CLILCD output, but
the user saw no pattern. That was API success without visible-rendering proof.
The manual wrapper now validates live topology and complete context lists,
declares context900=[60] only when absent, selects it on internal display-manager ID4 (gs list index1),
and verifies selection before invoking the existing two-second renderer on
NvSS output0. The two APIs have different output numbering schemes.

The wrapper captures the stock navigation context and restores it on completion,
renderer failure, and handled termination. Cleanup preserves a different context
if one is already active. An independent ten-second watchdog attempts restoration
if rendering stalls. This is not a hard vendor-call timeout or an atomic policy
hook; a page request can race a read/switch, and failed/unavailable dmdt can prevent
restoration. Keep the SD inserted throughout the test, use the stationary vehicle,
and do not change pages during the brief manual test. No application/system
partition is remounted or written by Stage2. The diagnostic context declaration
has no supported delete command; its membership is rechecked before reuse, which
requires this diagnostic's SD receipt.

Stage4 and Stage5-enable additionally read back context900=[60] and the cluster
topology before proceeding. Their existing Java bridge handles actual continuous
selection/release, raw Porsche/KDK requests, latest stock context/listener, other
pages and marker expiry. They do not use Stage2's direct debug switching. Stage3
installs disabled; context declaration comes from HMI initialization after enable
and restart. The addon, hook, native renderer, and all Stage0 binaries are unchanged.

STATUS now includes pattern/context and worker completion receipts. Launch exit0
alone is not a pass. Return the SD to review both worker logs and the context
snapshots after Stage2. Visible pixels and stock-map restoration still require
on-car observation. Automatic mode still requires a separate Stage4 review.

`r7-menu10` retains the on-car-passing Stage0 payloads and corrects Stage1
capture. The three returned menu9 collections had empty gs/gd and exactly
10240 bytes of gc, cut off after context73. The dmdt ELF calls _exit without a
stdio flush. A small QNX shared library sets stdout unbuffered, scoped only to
the read-only dmdt gs/gd/gc child queries; no service environment is changed.
Each query now has separate stdout/stderr and an explicit status. Empty or
failed queries make collection exit2. The collector also saves mount/df/path
information without writing the main filesystems. Future app-write actions now
explicitly sync before restoring read-only and still attempt read-only if sync fails. The helper passes a host
printf+_exit reproduction and the QNX libc import gate; actual capture is pending.

Stage0 passed all six native mocks. All collected reference libraries match the
normal MU1476 images. The TVMR reference now uses normal MIFS bytes: the earlier
boot copy differs only in two ELF PT_LOAD physical-address fields (six bytes),
with identical reviewed code and mappings. The output/context evidence remains
incomplete, so Stage2/install and Stage5 gates remain locked. Repeat Stage1
STOCK NAV once using this revision; another Stage0 run is unnecessary.

`r7-menu9` replaces rename-based readiness in BOTH the real renderer and the
projection mock. The returned menu8 log reports errno18 (Improper link) on
RAM-object rename. Audi's heartbeat writes directly to a flat RAM file.
Our replacement uses unlink + exclusive create + write + close, preserving the
existing strict marker format. It never truncates an object an old reader holds.
The short absent/partial interval is deliberately fail-closed; it is not an
atomic-rename guarantee and may cause a transient release/reacquire on a poll.
Stage0 exercises actual create, read, update, old-reader isolation and withdrawal
on /tmp, with mkdir/rename absent from its linked code. Both affected QNX
executables are rebuilt. Other production binaries/JAR remain unchanged.

`r7-menu8` corrects the projection mock's temporary-directory assumption.
The returned menu7 log confirms COMMAND CHECK PASS and display mock PASS,
then the projection mock aborts at mkdir under `/tmp`. The supplied boot
image links `/tmp` to `/dev/shmem`, which does not support subdirectories.
The mock now uses exclusively created flat RAM files, checks rename/replacement,
and reports filesystem failures with operation and errno, returning 2 instead
of aborting on environmental setup. Projection/hook/runtime/JAR payloads are
unchanged. Run Stage0 again; a filesystem error must still stop validation.
The real RAM marker operations remain in the test and are not skipped.
All other live /tmp writes already use flat files. Status and evidence collection
now use existence checks and stream reads, so QNX name-special RAM objects are
not silently excluded by regular-file checks or copied as device nodes.

`r7-menu7` audits commands against the normal MU1476 boot/MIFS/app images,
excluding recovery-only commands. `date` and `rmdir` caused exit 126 before
Stage0 began; Stage1 also used missing `tr`, and prepared-backup installation
used missing `cmp`. Timestamps and empty-lock removal now use the compiled
`pcm4tools.exe`; collection uses `sed`; backup equality uses `pcm4-verify`.
No recursive lock deletion is introduced. Nonempty locks remain intact.

Run **REMOUNT SD1 + WRITE CHECK r7-menu7**, then **COMMAND CHECK r7-menu7**.
It exercises the 18 required external commands, helper and shell job control,
writes an exclusive scratch directory on SD, and saves `entry-commandcheck.txt`.
It reads process/mount information and executes a benign Qnet shell command;
it does not start projection tests or modify applications. Stage0 automatically
runs the same check before any mock test. Failure preserves the error code and
stops Stage0. Actual vehicle execution remains necessary to validate the
runtime mount/loader/option behavior; offline ELF/import checks are not that proof.

`r7-menu5` removes shell `printf` dependencies from entry logging, saved results,
receipts, the SD remount helper, Stage1 collection and recovery checksums.
On the vehicle, the missing command was incorrectly reported as an SD write
failure even after SD1 WRITE PASS. Returned entry files were created but empty.
The remount and missing-command failures are separate boundaries. Run the
remount/write check once per insertion as needed, then Stage0. No binary
recompilation is required for this shell compatibility correction.

`r7-menu4` adds **REMOUNT SD1 + WRITE CHECK r7-menu4**, using the existing
M.I.B. individual-script route. It dispatches to MMX when necessary, targets
local `/fs/sda0` only, tries `mount -uw`, and checks real writes. If still
read-only, it obtains the exact SD1 backing device from `df` and tries the
device-backed `mount -o remount,rw DEVICE /fs/sda0` form used by the supplied
Porsche `remountSDCard.sh`. The script stops if device identity is ambiguous.
Success requires the probe's create/write/flush/remove operations to pass.
No persistent mount policy is edited. Run this action before Stage0 and save
the complete output if it fails. A generic M.I.B. "all done" banner is not a
write-test result; look specifically for **SD1 WRITE PASS**.

`r7-menu3` adds a separately built `sdprobe.exe` because the SD writable-mount
retry did not resolve the owner's create-file error. Build it through
`tools/build_pcm4_qnx.sh` (retrieve `controlled-test/bin/sdprobe.exe` from the
build host) before preparing this revision. Select **M.I.B. SD CHECK r7-menu3**.
This action bypasses saved-log creation and prints open/write/fsync/unlink
errors directly, with numeric errno and strerror. It tests unique short and
long temporary filenames at the SD root and project directory, removes only
its own files, and never overwrites existing paths. It makes no mount, hook,
graphics or application changes. Record the complete console output before
continuing; neither read/write mode bits nor a successful remount proves that
file creation will work. This is diagnosis, not a confirmed vehicle fix.

`r7-menu2` corrects a missing SD prerequisite found after the entry point ran
but could not create its log. The supplied `apps/mounts -usb` calls
`mount -uw $VOLUME`; our first revision omitted that step. Entry now retries
failed log creation after requesting a writable mount of the SD volume only.
If that update or the retry fails, no tests start. Regression tests cover both
successful retry and refused mount. The actual vehicle mount state remains
unconfirmed until the returned entry log shows the result.

2026-10-31 launcher diagnostic update (`r7-menu1`): the first vehicle attempt
opened empty Stage0/Status consoles and created no logs or state. This does not
establish that a native test ran. The revised card adds an entry log before
QNX/MMX dispatch and restores the complete supplied M.I.B. library search path.
Stage wrappers now live beside the existing `esd/scripts` wrappers. A separate
M.I.B. entry check uses the original `individual.sh` plus diagnostic-only
`mod/command.sh` and `custom.sh`. The dispatcher avoids Qnet self-launch on MMX.
First run **M.I.B. ENTRY CHECK - no tests**, then return the card if the console
is blank. Inspect `pcm4-tests/entry-diagnostic.txt`. An entry PASS verifies only
the shell/SD write boundary, not native execution. Native/Java r7 payloads are
unchanged and all live-stage review gates remain locked.

Current private candidate is `pcm4-gem-r7-sd.zip`, paired with
`pcm4-mu1476-integration-r7.zip`. It includes the deferred control worker,
expanded Stage0 tests, Stage5 and explicit Backup, Export,
Verify, and Stage4/5 Stop-and-Restore actions. Read `integration/BACKUP_RESTORE.md`
in the repository, or `BACKUP_RESTORE.md` in the prepared project folder.
See `integration/CONTROL_REQUESTS.md` for r7 request handling and limitations.
Restore any existing candidate using its matching recovery backup before installing r7.
See `integration/STAGE5_AUTOSTART.md` in the repository (also included in the
integration package). The older `pcm4-gem-reference-sd.zip` remains Stage0–4 only.

**Use at your own risk. Not tested on a real car.** The menu, QNX `on` dispatch,
background worker lifetime, mounting and GEM reload behavior all require target
validation. A menu launch is not a successful vehicle test.

The inspected 20220723 K5186_1/MU1476 AIO enables developer mode/GEM, installs the
M.I.B. SD launcher, and supplies a reduced AIO menu. Its menu uses
`esd/Launcher-sda0.esd`; its installed link points to that file on SD1. We append
an original, separate `PCM4_tests` screen to that existing file. No replacement
of the M.I.B. launcher, OEM GEM executable, or cluster firmware is needed.
Verify that M.I.B. actually appears on your car before relying on this route.

References:
- https://github.com/harman-f/MHI2_US_POG11_K5186_1-MU1476-AIO/blob/main/README_AIO.txt
- https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash

## Prepare on the computer

Use a **separate runtime-only M.I.B. SD card**, after the AIO firmware update has
finished. Never insert the original AIO firmware card for these tests: its
`Swdlautorun.txt` can start another firmware update. The preparer refuses update
metadata and firmware directories. Normal M.I.B. launcher update metadata also
must be absent from the runtime-only copy; the launcher is already installed.
Keep the original card and an unchanged copy of the runtime card separately.

With an existing runtime SD tree containing its normal M.I.B. files/menu, and
both extracted test packages:

```sh
python3 tools/prepare_pcm4_gem.py \
  --sd-root /Volumes/YOUR_RUNTIME_SD \
  --controlled /actual/extracted/pcm4-mu1476-controlled-test \
  --integration /actual/extracted/pcm4-mu1476-integration-r7
```

This verifies package SHA256SUMS, copies the packages into `pcm4-tests/`, adds
wrappers and backs up the menu as `esd/Launcher-sda0.esd.before-pcm4`. No car is
contacted. This complete card contains proprietary-derived files: keep private.
The preparer refuses to overwrite an existing preparation. Re-enter GEM or
restart PCM manually if its menu definitions were already loaded.

AIO source used for offline validation is the local ignored extracted package.
An ignored prepared reference card is `private/releases/pcm4-gem-reference-sd/`;
its ZIP is **private and unapproved for live graphics**, and does not install the
M.I.B. launcher on a stock unit. It only works with the already-installed SD1 link.

Initially only stages0/1 and status are usable. Stage2, installation and enabling
remain blocked. After Stage0 passes and Stage1 evidence has been reviewed on the
computer, prepare a fresh copy with `--approve-reviewed-profile`. That is an
explicit human review assertion, not an automatic topology validator. It approves
only output0/displayable60/priority100/448x448 and `/armle/lib/libnvss_video.so`.
Stage2 also verifies the NvSS hash before launch. A different library path or
route requires a reviewed code/profile change; do not simply unlock it.

## Select the menu actions

Keep SD1 inserted and writable. Open GEM and select `PCM4_tests`.

1. Stage0 native mocks. Read the exit status and save its log.
2. Stage1 collect stock nav, other page, and stock wired CarPlay separately.
   Select the corresponding cluster page/phone condition BEFORE each action.
   Return SD evidence privately for review before continuing.
3. After host review, Stage2 starts the bounded two-second pattern worker.
   The action returns to GEM; inspect its separate worker log and actual pixels.
4. Stage3 has separate preflight, install-disabled and J9 probe actions.
   Copy the installation backup to your computer before enabling. Restart PCM
   manually while disabled and check stock behavior, as in the onboarding guide.
5. Stage4 Enable, disconnect phone and restart PCM manually, then Start renderer.
   Connect the phone only after the renderer starts. Use enabled collection and
   Status during the handover tests in the onboarding guide.
6. After successful on-car Stage4 review, Stage5 AUTO enables hook-launched
   renderer supervision after the next manual PCM restart. No manual renderer
   launch is needed. Stage5 STOP requests automatic shutdown and Java release.
   Both review flags are needed when preparing an unlocked Stage5 card:
   `--approve-reviewed-profile --approve-stage4-autostart`. Do not assert review
   before performing those vehicle tests.

Install, enable, disable and restore explicitly remount `/mnt/app` writable for
the operation and read-only afterward, even if it was previously writable. Do
not run during other maintenance. Remount failure stops the operation; no flash
unlock or filesystem protection bypass is supplied. A successful install action
does not imply a successful J9/stock-startup/phone test. Restarts are always manual.

Menu actions are dispatched with `on -f mmx /bin/sh ...`; paths refer to SD1 as
`/net/mmx/fs/sda0`. Scripts reject a recognizable RCC environment. No SSH or
keyboard is needed for normal menu operation, but independent recovery access is
still required. The renderer/pattern supervisor detaches from menu input; it
ignores hangup and writes to SD. GEM Back is NOT the stop mechanism.

## Finish and clean up

| Test | Automatic cleanup | Operator action |
|---|---|---|
| Stage0 | Test programs exit; no real graphics opened | Retain log; investigate crashes before progressing |
| Stage1 | Collector exits; no application files changed | Keep private collection, including copied OEM libraries |
| Stage2 | Pattern driver hides/closes/unloads its graphics resources on normal exit | Check worker log and stock map; use Stop if necessary |
| Stage3 | Installer releases temporary files; candidate stays installed disabled | Keep backup; restore if ending the experiment |
| Stage4 | Renderer disconnect/exit withdraws readiness and closes graphics resources; Java restores stock request | Select Stop/Disable, wait for worker exit, then manually restart PCM |
| Stage5 | Supervisor stops its renderer on disable or parent loss; retries are bounded | Use Stage5 Stop or full Stop/Disable, wait for supervisor lock removal, then restart PCM |
| Full removal | Restore action restores originals and removes integration payload | Manually restart, verify stock behavior, then restore original SD menu on computer |

Stop/Disable creates a stop-request file and requests Java release. The worker
signals only its own child with SIGTERM and waits for normal teardown. There is
no killing from persisted PID files, forced SIGKILL, service killing, or automatic reboot. A blocked
vendor call can prevent completion: keep logs and use the independent recovery
procedure. Disabled native hooks remain loaded until PCM restart. Java release
is subject to polling/native call delays; normal readiness TTL is3s plus polling.

Status shows worker/action locks, activation, readiness and the last menu-action
exit status. A background launch exit0 means only that launch was requested;
its separate `*-worker.txt` records completion or error. Locks are acquired
before background launch. If a restart/power failure leaves locks, they are
intentionally not auto-cleared using stale PIDs. After a confirmed full PCM
restart, remove SD safely and remove ONLY stale `state/action.lock` or
`state/worker.lock` on the computer. Retain `state/backup-path` and logs.

Full restore uses the exact backup recorded by the SD or internal receipt. Installer guards
reject later file edits. Failed/partial installation retains the path and backup
for review; do not force restore or delete state to retry blindly. No automatic
log/backup deletion is performed. Stage4/5 Restore requests shutdown and waits
for workers before replacing files; a timeout stops restoration for review.

After full vehicle restore and successful stock restart, use the computer to
restore `Launcher-sda0.esd.before-pcm4` over `Launcher-sda0.esd`. Archive private
logs/backups, then remove `pcm4-tests/` if desired. This removes our menu and SD
files, and leaves the installed M.I.B./GEM setup intact.

Follow `controlled-test/ONBOARDING_TEST_GUIDE.md` for the detailed observations,
stop conditions and recovery requirements. The menu does not waive those gates.
