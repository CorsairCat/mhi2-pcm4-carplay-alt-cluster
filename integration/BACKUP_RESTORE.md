# Application backup and Stage4/5 restore

**Use at your own risk. Not tested on a real car.** This is a verified application
snapshot for reversing this project. It is not a full flash/partition backup and
cannot recover an unbootable OS or replace independent recovery access. It
returns the two changed application files to the inspected pre-project AIO
baseline, not to pre-AIO Porsche firmware.

Use the **r7** integration and `pcm4-gem-r7-sd.zip` for this procedure.
Older ZIPs are retained as historical candidates; r7 supersedes them for new
installs. Its unchanged recovery protocol supports actual r4/r5 manifest formats.
Do not edit hashes to accept an unknown firmware or another mod's changes.

## GEM actions

- **BACKUP originals to SD:** run BEFORE installing. Reads/verifies the stock
  application targets and makes a new `pcm4-tests/backups/baseline-*` snapshot.
  It refuses an already modified installation rather than calling it stock.
- **EXPORT installation recovery backup to SD:** use while installed to copy
  the ORIGINAL recovery snapshot, not currently patched files. It also upgrades
  a valid legacy r4/r5 backup into a self-contained recovery export.
- **VERIFY saved recovery backup:** verifies the exported/baseline snapshot
  recorded on this card, or the internal installation backup if no SD copy is
  recorded. Status displays the exact paths so the operator knows which was used.
- **Stage4 / Stage5 STOP and RESTORE:** both use one common guarded procedure.
  It verifies recovery data and recognizes current installed/already-original
  files, requests both manual and automatic shutdown, disables next-start flags,
  waits up to10 polling intervals for tracked workers, then invokes guarded
  restore. A final QNX process inventory refuses an untracked running renderer.

Installation still automatically creates its own fresh internal recovery snapshot
BEFORE replacing anything, then exports it to SD. Explicit backup is additional
insurance. Copy SD recovery data to the computer before enabling. If SD export
fails after installation, the candidate remains installed DISABLED with its
internal backup receipt; inspect Status and retry Export. Do not reinstall blindly.
A failed stage action does not always mean no files were installed.

No backup, original, removed addon or test log is automatically deleted. Removed
candidate files are moved into the selected recovery directory as `*.removed`.
Original dependencies are restored and verified before any addon is removed.
Each stock file is staged beside its destination, verified and atomically renamed.
An interrupted restore can be retried: originals, missing addons and missing stock
files are accepted when the recovery snapshot is valid. Unknown later file edits
are refused. This is not an atomic transaction across both stock files or a
power-failure-proof filesystem recovery method.

A blocked vendor call can prevent worker shutdown. In that case restore stops
before replacing files; activation remains disabled. Retain logs, restart PCM
manually and retry. No forced process killing or automatic reboot is supplied.
Always manually restart PCM after a successful restore: already loaded native
hooks and Java classes cannot be undone just by replacing their files on disk.

## What a recovery snapshot contains

```text
manifest                 original and installed hashes, fixed target paths/modes
install.sh               saved original project recovery implementation
pcm4-verify              ARM/QNX streaming SHA256 utility
recovery.sha256          checksums for recovery tools, manifest and both originals
dio_manager.original     pre-project executable
lsd.sh.original          pre-project HMI startup script
```

Internal installation snapshots also have progress markers. The manifest records
that added targets did not previously exist. Both stock originals must match the
known inspected MU1476 baseline. This is not a general-purpose arbitrary-file
restorer. SHA256 detects accidental corruption; these are not signed backups.
Keep all snapshots and exports private because they include OEM files.

The internal `pcm4-projection/backup-path` receipt and SD `state/backup-path` point
to the exact installation backup. A fresh r6 GEM card can use the internal receipt;
if SD/internal receipts disagree, recovery stops for review. It never picks the
newest backup based only on its filename.

For an existing r4/r5 installation, preserve the original card and copy only its
`pcm4-tests/state/backup-path` to the new card's same location (create `state/` if
needed). Do not copy stale worker locks or review flags. Those releases did not
create an internal receipt. If the old receipt is lost, use a shell to identify
and verify the exact legacy snapshot; do not guess among multiple backups.
Export it with r6 recovery code before relying on it without the old package.

## Independent shell recovery

From an MMX shell, with the exact backup selected and the project renderer stopped:

```sh
sh /actual/backup/install.sh --verify-backup /actual/backup
# Mount app writable using the established procedure.
sh /actual/backup/install.sh --restore /actual/backup
# Return app read-only, then restart PCM manually and verify stock operation.
```

The saved installer does not remount filesystems. GEM wrappers temporarily mount
app RW and return it RO; shell callers manage this themselves. A saved installer
can run from internal storage or an SD export and needs no original payload ZIP.
For a LEGACY snapshot lacking the tools, use the validated r6 package:

```sh
sh /MEDIA/r6/install.sh --verify-backup /mnt/app/root/pcm4-backup-EXACT
sh /MEDIA/r6/install.sh --export-backup /mnt/app/root/pcm4-backup-EXACT /MEDIA/NEW-recovery
```

For an installed unit, disconnect the phone, select Stop/Disable, and wait for
both manual/automatic workers to exit before direct restore. Stop requests are
`/tmp/pcm4-renderer-stop` (automatic) and the active card's `state/stop` (manual).
The supervisor lock is a **flat file**, acquired with shell noclobber, because
QNX `/tmp` is shared-memory storage without ordinary nested directories. Never
remove a lock merely to bypass restore's running-process checks.

## Audi reference comparison

The Audi Tegra MU1438 installer makes a timestamped internal snapshot containing
its installer, manifest, checksum utility, previous files and hashes. Restore
uses that saved installer, accepts recognized installed or previous contents,
and retains removed addons in the backup. We use the same recovery principles,
plus explicit SD backup/export actions and stage-specific stop/wait controls.
Source: https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/main/scripts/unit-install.sh

The Audi MHI2Q project documents `.carplay-stock` backups for replaced/edited
files and removes newly added files on uninstall. Its broader Qualcomm install
is not an interchangeable Porsche procedure.
Source: https://github.com/luka-dev/mib2q-carplay-rgi#deployment

## Offline validation

Host checks cover read-only standalone backup, corruption refusal, saved installer
execution without the original package, prepared-backup installation, partial
install rollback, interrupted-restore retry, idempotent restore, active supervisor
refusal and actual historical r4/r5 manifests. GEM harness tests exercise manual
and automatic stop/wait paths. Target filesystem, process inventory, mount and
QNX shutdown behavior still need vehicle validation.
