# Stage5 shell supervision: r8-menu20-shell-fixes

This candidate returns startup to shell supervision. The native renderer still
performs decoding and drawing. The native supervisor executable and independent
renderer watchdog thread are not used by this candidate. Updating the SD does
not update the installed PCM. Offline tests pass only where recorded in the
build evidence; successful QNX startup and vehicle recovery remain unverified.

## One startup path

PCM starts dio_manager, which loads the enabled, identity-checked hook. The hook
checks autostart once and requests one detached launcher thread. The launcher
starts /bin/sh supervisor.sh with reset signals and a minimal environment. Hook
flight records include the gate decision, request result, spawn result and exit
status. There is no supervisor replacement/retry loop in the hook.

The shell sets library paths, conditionally clears LD_PRELOAD, validates the
parent and acquires one exclusive flat lock. A pre-existing lock is retained:
restart PCM rather than deleting the lock or signalling a PID saved in a file.
The owner opens a fresh lifecycle log and launches the renderer directly as its
child, with both the OEM owner and the supervisor's actual PID as arguments.
There is no supervisor ownership socket and no new firewall rule.

## Progress and recovery

The renderer publishes a complete bounded health snapshot from its main loop
roughly once per second. The shell checks once per second. Only a complete
PCM4HEALTH1/END1 snapshot matching its current child PID with a changed monotonic
value resets the missed-progress counter. Missing, incomplete, wrong-PID or
unchanging health does not count as progress. Video frame count does not drive
this check, so static maps can hold indefinitely while the main loop runs.

After15 consecutive missed checks (about15seconds plus shell scheduling), the
shell asks only its own child to terminate, waits up to3seconds, then requests
SIGKILL if necessary and confirms exit for up to3 more seconds before reaping.
Signal or delay failures stop recovery with exit2; uncertain child ownership
retains the lock. Health input rejects FIFOs/devices and accepts QNX named RAM
files. See PCM4_SHELL_SUPERVISOR_FIXES_20261101.md for details and assumptions. A kernel/driver hang is not guaranteed to
recover from signals or process exit; this is not a hard real-time deadline.
If /tmp cannot accept health writes, the shell cannot prove progress and will
use the same bounded recovery policy, recording the timeout in its log when
possible. Progress confirms an operating loop, not successful image presentation.

There are at most three renderer launches per shell run, separated by2seconds.
Because the hook requests the shell once, automatic supervisor death is not
recovered until the next OEM startup. A three-attempt limit or unexplained stale
lock requires PCM restart and preserved evidence. No persistent attempt journal
or periodic per-tick lifecycle logging is used. Renderer/vendor stdout/stderr
is suppressed; the shell's own lifecycle output is bounded by its launch limit.

Java acquires context900 only after decoded readiness and eligible navigation
state. Old readiness expires; quiet pictures refresh readiness while the main
loop operates. Shell progress health and decoded readiness serve different roles.
Manual Stage4 has no automatic supervisor/hang recovery; use it only explicitly.

## Migration and recovery

Stop automatic mode and manually restart PCM before restoring the current native
supervisor installation. Restore using its exact sealed backup; the installer
still recognizes historical manifests containing pcm4-supervisor and preserves
recovery files. Restart PCM, then install this matched shell candidate disabled.
Do not overwrite live binaries or mix manifests and installation receipts.

Run the J9 probe, enable and restart, then select Stage5 AUTO and restart again.
Connect the phone and collect enabled evidence. Require hook autostart-spawned,
a shell supervisor log, a renderer progress-confirmed record, decoded readiness
and actual cluster output. Check startup again after a second PCM restart.
No shell health line alone proves decoding, takeover or physical presentation.
The SD is needed for GEM/evidence collection, not installed automatic operation.
