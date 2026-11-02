# Stage5 rendering alongside the Stage6 Java database test

The r11 script update removes the blanket rendering-stop requirement from the
Java-only Stage6 test when the exact Stage5 native hook is installed.

## Starting from working, automatically enabled Stage5

1. Select Stage6 INSTALL JAVA DB TEST while Stage5 is installed. The native hook
   is verified and not rewritten; enabled/autostart flags stay unchanged.
2. Run Stage6 J9 LINKAGE PROBE, then restart PCM once to load the Java changes.
3. Connect CarPlay. Stage5 video rendering runs alongside the Java DB test.
4. Select Stage6 DB STATUS, then DB TEST WRITE.
5. Restart PCM; verify automatic rendering returns, then select DB READ AFTER
   RESTART. Expect the saved test value from a different HMI session.

If Stage5 automatic startup was disabled, select Stage6 ENABLE AUTO before the
restart. In java-test mode this verifies exactly the Stage6 test JAR and Stage5
hook and uses the existing control.sh enable/auto-enable actions. It does not
require migration, a full DB profile or a running Java DB worker before reboot.
The old Stage5 AUTO action and old settings actions still require the original
Stage5 JAR; use the Stage6 enable action and STATUS for this hybrid installation.

The Java DB test only exercises the probe key; it does not advertise a different
video profile, publish full-mode settings or activate configurable geometry.
That geometry still requires the full Stage6 hook.

## Moving to full Stage6 or Stage7

STOP/DISABLE, restart, then INSTALL FULL DB OVERRIDE. Native replacement remains
protected by the existing inactive-renderer check. Continue the Stage6 full-mode
migration, preference and enable procedure. A full-hook installation cannot be
downgraded to the Stage5 hook while rendering is active.

## Scope and validation

Only installer/enable scripts and documentation changed in this revision. All
compiled Java/native binaries, Stage5 payloads and Stage7 behavior are unchanged.
Host tests exercise the actual installer, including active flags/lock, unchanged
hook inode/content, preserved startup flags, hybrid/full enable paths, rejected
active native downgrade, full-mode persistence prerequisites and recovery.
OEM Java loading across an in-place JAR replacement and simultaneous DB/video
operation still require vehicle validation. Installation does not hot-reload Java;
restart is required before relying on the test worker.
