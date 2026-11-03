# Shell supervisor failure handling: r8-menu20-shell-fixes

This release fixes the three reproduced gaps in the earlier r8-menu20-shell
candidate. It preserves one shell launch per OEM startup and three renderer
launches maximum. No native supervisor, supervisor restart layer, ownership port
or renderer watchdog thread is added.

## Corrections

- TERM/KILL failures are checked. If the child still exists after a failed
  signal, the supervisor stops recovery with exit2 and retains its lock. After
  a successful KILL request it checks up to three further one-second intervals
  for disappearance. It does not call wait while its child is known alive.
  Cleanup does not repeat failed termination or clear uncertain ownership.
- Polling, shutdown grace and restart delays all use a checked sleep call. A
  failed delay stops recovery with exit2; iterations cannot masquerade as elapsed
  seconds and immediately exhaust all launch attempts. Cleanup attempts ordinary
  child shutdown; if that cannot be established, ownership evidence is retained.
- Health reads reject FIFOs, directories, devices and sockets before opening
  contents. Normal files and QNX named RAM files are accepted. Parsing rejects
  more than64 body lines, incomplete records and wrong child identities; only a
  changed complete progress timestamp counts as progress.

The QNX compatibility branch matters: /dev/shmem objects may have S_IFNAM instead
of S_IFREG. For non-regular paths the shell reads metadata with ls -ldn and accepts
only the documented named-special type before checking readability. This follows
[QNX 6.5 RAM filesystem documentation](https://www.qnx.com/developers/docs/6.5.0SP1.update/com.qnx.doc.neutrino_user_guide/fsystems.html)
and the [ls file-type documentation](https://www.qnx.com/developers/docs/6.5.0SP1.update/com.qnx.doc.neutrino_utilities/l/ls.html).
Requiring only test -f would risk rejecting valid PCM health snapshots.

## Scope and remaining assumptions

The trusted renderer writes the same fixed RAM health path in place and bounds
its normal snapshots below2KiB. The metadata test and open are separate shell
operations: replacement by another writer between them, or a blocked filesystem
resource manager, is not made completely nonblocking by this guard. The S_IFNAM
compatibility case is verified with injected documented metadata on the host;
it still needs confirmation using actual PCM health files. Child liveness checks
assume the renderer keeps the same credentials as its parent, as implemented.
Kernel/driver hangs, OS termination and shell interpreter faults cannot be ruled
out by this update. SIGKILL can leave a stale lock and requires PCM restart, as
agreed. No automatic supervisor replacement is added.

## Validation and delivery

Evidence is in private/releases/r8-menu20-shell-fixes-build/. Host regression
coverage includes failed TERM, failed KILL, successful KILL without disappearance,
failed polling/backoff delays, FIFO health, QNX named-RAM metadata, unavailable
log output, startup/stop, duplicate ownership, static maps and actual host
renderer decoding/hang recovery using a synthetic decoder. Production timing is
shortened only in isolated fixtures. Host tests are not execution of the QNX
shell or ARM executable on a PCM.

Active native sources and packaged binary hashes match r8-menu20-shell exactly;
these are shell error-handling changes, so no new native compilation is needed.
The Java addon is unchanged. Previous native regression and static import
reports are retained with explicit reuse provenance; shell, menu and installer
checks are rerun for this release. The old source/archive and card payloads are
preserved in the previous release and pre-update backup.

Use the restore/reinstall sequence in PCM4_SHELL_SUPERVISION_20261101.md. Updating
PATCH changes the installer payload, not files already installed on the PCM.
Require the next on-car run to show shell startup, renderer progress, decoded
readiness and physical cluster output. On-PCM validation remains pending.
