> Current SD workflow: [Install with or without PCM native UI](../installer/COMPLETE_INSTALL.md).
> The staged instructions below document the earlier development workflow.

# Stage6: native persistence and cluster preferences

Stage6 adds a database test and a full database-backed override candidate.
Stage5 remains present, with its exact baseline binaries and recovery files.
Stage7 adds the stock Car settings subpage through separate actions; Stage6 itself has GEM actions only.

The controls are override on/off, cluster mode (instructions/map/both), speed
limit on/off, and ETA on/off. Enable/disable applies at the next CarPlay
connection. Mode/speed/ETA retain the existing live showUI/keyframe path.
Existing turn-card placement is preserved during migration, with no new Stage6
placement menu. Migration preserves unset speed/ETA policies until selected.
The phone determines the final availability/rendering of the requested content.

## Deployment scope

The separate Java DB test replaces only the addon JAR and leaves the native
Stage5 hook installed. The full candidate replaces the JAR and the native hook.
The renderer, decoder, shell supervisor, dio_manager and lsd.sh stay byte-identical
to the supplied Stage5 baseline. New storage operations run in a single daemon
thread inside the existing HMI JVM and use its live storage service. No extra
DSI client/JVM accesses the DB. The J9 probe only checks class linkage.

Namespace: 20547 (0x5043). Profile key: 0x4D340001. Test key: 0x4D340002.
The stored profile includes a format tag, the existing eight layout/policy bits,
and bit 8 for override enabled. Foreign/malformed stored values are refused.
There is no official allocation/reservation for these identifiers. Their numeric
representation fits the interface; end-to-end acceptance is a vehicle test gate.

Stock storage routes to the persistence service; stock recovery scripts identify
its database as /var/fw/persistence.sqlite. We never edit SQL files directly or
remount /mnt/app for a preference change. A flush is requested after each write,
followed by readback. Flush dispatch/readback does not prove power-loss durability.

Full mode publishes two bounded flat RAM slots /tmp/pcm4-db-settings-a and -b.
The native hook selects the newest complete valid slot, retaining an older slot
if the other is incomplete. Missing/invalid slots disable our advertisement for
a new connection. Snapshot reads do not create directories or rename files in
QNX shmem. Enable is latched per connection so it cannot change halfway through
negotiation. No new network port is introduced. The existing Stage5 maintenance
disable/release overrides the preference.

## Exact initial test sequence

Keep the SD inserted. Use the matching Stage6 SD package, which includes the
Stage5 baseline. These are manual actions; none restarts the PCM automatically.

1. When the exact Stage5 native hook is installed, automatic Stage5 rendering
   may remain enabled while installing the Java DB test. The test installer
   replaces only the addon JAR and mode marker, preserving the hook file and
   existing enabled/autostart flags. Restart is still needed to load the new Java
   classes. Native replacement/downgrade still checks renderer quiescence. No
   new locks are added and no saved PID is killed.
2. Open **PCM4 Stage6 DB** and select **INSTALL JAVA DB TEST**.
3. Select **J9 LINKAGE PROBE**. A pass does not prove DB access. Restart PCM.
   Existing Stage5 automatic rendering resumes after restart alongside the DB
   test. If automatic mode was disabled, Stage6 **ENABLE AUTO** now explicitly
   accepts this exact test-JAR/Stage5-hook combination without a full DB profile.
   Do not use the old Stage5 AUTO action while the test JAR is installed: its
   baseline identity check intentionally requires the original Stage5 JAR.
4. Select **DB STATUS**, then **DB TEST WRITE**. This writes only the test key.
   Save the result/log. If the worker is absent, restart and inspect status.
5. Restart PCM manually, then select **DB READ AFTER RESTART**.
   It must read the expected tagged value from a different HMI session. Same-
   session readback is rejected as a persistence-test result. This validates restart
   persistence, not abrupt-power-loss durability.
6. Before changing the native hook, select **STOP tests / DISABLE**, restart PCM,
   then select **INSTALL FULL DB OVERRIDE** and restart again. This action
   is independently selectable; the earlier test is the recommended sequence,
   not an unlock requirement. There are no new maintenance locks or review gates.
7. Select **MIGRATE CURRENT SETTINGS**. This copies legacy selections once and
   enables the override preference to preserve the existing Stage5 behavior.
   If valid DB settings already exist, they are loaded without overwriting them.
8. Select the desired mode, speed limit and ETA options under **Stage6 Options**.
   Select **OVERRIDE ON**. Check DB status for `full=true loaded=true`.
9. Select **ENABLE STAGE6 AUTO**, then restart PCM. This uses the existing Stage5
   shell supervisor. Connect CarPlay after the HMI has started and loaded settings.
   Verify the cluster image; successful DB saving does not prove video output.

For ordinary settings changes, use **Stage6 Options**. To test override OFF,
select OFF, disconnect/reconnect CarPlay, and verify stock cluster behavior with
normal main-screen CarPlay still available. Re-enable and reconnect to test ON.
The old Stage5 settings actions remain present for rollback but their baseline
binary verification rejects a Stage6 overlay. They do not write the Stage6 DB.

## Return to Stage5

Select the existing **STOP tests / DISABLE**, restart PCM, then select **RESTORE
STAGE5 BINARIES** under Stage6. This restores the exact baseline JAR and hook,
removes the Stage6 mode marker, and leaves the DB values and legacy setting
files intact. Restart PCM. Use the existing Stage5 enable/automatic workflow.
For a complete stock uninstall, first restore Stage5 binaries, then use the
existing verified Stage5 stock recovery procedure. Keep the original backups.

Binary changes use verified staging files and rename on /mnt/app, followed by
sync and read-only remount. A pending receipt remains if interrupted. A partial
overlay remains disabled; retry or restore through Stage6. A power failure
during installation still requires recovery access; no atomic two-file commit
or successful HMI startup is claimed.

## Logs and validation limits

GEM stores action/entry logs on SD through the existing dispatcher. The Java
worker overwrites bounded RAM health, response and snapshot files; it does not
append an unbounded log. Its request file has bounded framed content, a nonce
and a 12-second caller timeout. Requests left by a prior HMI process are not
replayed on startup. A timeout reports failure and does not assume rollback of
a DB operation that may finish later.

Offline tests model persistence, failures, snapshot parsing and both advertisement
paths. Cross-compilation and static import checks do not establish that the new
storage class loads or the DB accepts the namespace on a real PCM. Follow the
staged probe and restart-read test before enabling the full candidate.
