# Simplified automatic supervision: r8-menu20-shell-fixes

See [supervisor failure fixes](PCM4_SHELL_SUPERVISOR_FIXES_20261101.md) for this release’s corrections.

The subsequent r8-menu20-reconnect-grace candidate retains this supervisor and
adds bounded renderer transport recovery; see
[reconnect behavior](PCM4_RECONNECT_GRACE_20261101.md).

The latest r8-menu20-frame-deadline candidate additionally bounds unfinished
packets to five seconds; see [packet deadline](PCM4_FRAME_DEADLINE_20261101.md).
It retains the same three-launch shell policy.

This candidate replaces the native supervisor with an explicit shell loop. The
native hook and renderer remain necessary for receiving/decrypting video and
hardware decoding/drawing. Supervision no longer depends on a separate compiled
supervisor, its ownership socket, a restart journal or a watchdog thread inside
the renderer. This is a new candidate built from the working shell approach;
it is not a claim that its added progress monitoring has been tested on a PCM.

## Execution

```
PCM starts dio_manager
  -> enabled hook initializes
  -> autostart flag requests ONE shell supervisor
  -> shell sets known library paths and acquires exclusive lock
  -> shell launches renderer as its direct child
  -> renderer receives hook video on internal TCP19820
  -> renderer decodes; decoded readiness allows Java takeover
```

Every second the shell checks whether its child is alive and whether its main
loop published a new, complete progress snapshot. This reads the existing runtime
health file using shell builtins. The child PID must match and the monotonic
value must change; partial or stale data does not prove progress. Static video
is healthy because the main loop keeps operating without new frames.

A renderer exit or15 missed progress checks causes bounded recovery: terminate
only this child, allow3seconds for shutdown, request SIGKILL if necessary, confirm exit, reap,
and wait2seconds before another launch. Limit: three launches per shell run.
There is one shell launch per hook initialization; there is no background loop
that continually replaces supervisors and resets their limits. Stop flags or
owner loss terminate the child and stop supervision. Kernel/driver hangs are not
guaranteed recoverable through signals or process exit. Manual Stage4 has no
automatic supervisor; its hung process needs explicit recovery.

Delay errors or unconfirmed child termination stop recovery and retain ownership evidence when necessary. Health reads reject FIFOs/devices and accept QNX named RAM objects.

The shell lock is intentionally simple. If a hard crash leaves it behind, keep
it as evidence and restart PCM. No automatic stale-PID signalling or lock deletion.
The native renderer still checks its original owner and actual supervisor parent.
Lifecycle logs are bounded by three attempts; vendor output is suppressed. If
health writes fail, progress cannot be established and the shell uses the same
bounded recovery limit.

## Startup diagnostic correction

The prior native wrapper had a second unconditional `unset LD_PRELOAD` under
`set -e`, despite the launcher's minimal environment omitting LD_PRELOAD. This
bypassed the compatibility guard already used elsewhere in this project for
historical shell unset failures. It is a concrete additional pre-exec failure
path under that behavior, not proof of the vehicle's actual exit status.
The new shell conditionally unsets only a present variable and handles errors
explicitly. Hook traces now record autostart-off/request, spawn failure/success
and the shell exit status. Startup preparation is not reported as image success.

## Validation and limits

Evidence: `private/releases/r8-menu20-shell-build/`.

- All active native targets cross-compiled in the existing QNX6.5 Docker on home.
  The unused native supervisor is excluded from active build/package paths.
- Hook and renderer pass static saved-MU1476 libc/libsocket import checks.
- Host ASAN/UBSAN runtime/hook regression suite passed.
- Shell fixtures exercise three-launch limits, complete/current-PID progress,
  static frame counts, missing/wrong/partial progress, ignored TERM escalation,
  duplicate/stale locks, disabled startup, stop, owner loss and unset compatibility.
- Actual host renderer plus synthetic NvSS verifies shell startup, decoding,
  static-picture hold and blocked-decoder termination. These are host processes,
  not execution of the compiled ARM binary or the actual QNX shell.
- GEM and installer tests passed; historical recovery manifests remain accepted.
- HMI addon is unchanged from the stream-progress release. Geometry, ports,
  stream/keyframe logic and Java ownership behavior retain that release's settings.

No on-PCM startup, physical image or hang-recovery result is claimed. The next
vehicle test must establish shell startup, renderer progress, decoded readiness
and actual output in that order. The prior working shell implementation does
not validate all of this candidate's new monitoring behavior.

## Upgrade from the current installed native-supervisor candidate

Updating PATCH prepares the installer; it does not change the installed PCM.
Use the exact recorded recovery backup and the existing menu sequence:

1. Phone unplugged: Stage5 STOP automatic renderer/release. Restart PCM.
2. Stage5 RESTORE originals (UNINSTALL), require exit0. Restart PCM.
3. COMMAND CHECK and Stage0 native mock tests, require success.
4. Stage3 read-only preflight, BACKUP originals, VERIFY saved recovery backup.
5. Stage3 INSTALL DISABLED, then J9 loading probe, require success.
6. Stage4 ENABLE, then manually restart PCM.
7. Stage5 AUTO renderer, then manually restart PCM.
8. Connect phone. Check STATUS for autostart-spawned, shell supervisor startup
   and renderer progress confirmed; confirm actual cluster image. Do not run
   manual Stage4 START while automatic mode is enabled.
9. Collect enabled evidence while connected; repeat the automatic startup check
   after a second PCM restart. Retain all logs on any failure.

A new SD alone cannot remove the old supervisor already installed on the PCM.
Restore/reinstall changes the matched installed files and keeps original recovery
material intact. Stop on an action failure; do not exchange backup manifests.
