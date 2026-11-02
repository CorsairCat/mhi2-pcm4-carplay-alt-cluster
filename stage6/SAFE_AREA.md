# Configurable cluster safe area

This Stage6/7 native-hook update adds calibration settings. Stage5 recovery
binaries and scripts are preserved. The Java JARs, renderer, supervisor, video
resolution (448x448), physical-size metadata and drawUIOutsideSafeArea=false
are unchanged. No extra monitor or timer is added.

## One-time upgrade

Copy the contents of the new SD bundle's top-level folder onto the test SD card.
Use the existing STOP/DISABLE action, then restart PCM before replacing binaries.
If using Stage6 full, choose Stage6 INSTALL FULL DB OVERRIDE. If using the Stage7
CAR page, choose Stage7 ADD CARPLAY SETTINGS PAGE to retain that page.
Both use the new native hook; Java files have the same bytes as before.
Restart PCM, check the existing DB status/migration as needed, then use Stage6
ENABLE AUTO and restart as in the existing installation guide. Do not use the
Stage5 installer for this feature: the preserved Stage5 hook has fixed geometry.
No previous test receipt is required to install the updated Stage6/7 build.

## GEM controls: PCM4_SafeArea

- STATUS: saved rectangle and the configurable hook's last advertised rectangle.
- DEFAULT 300x300: origin74,74; right/bottom374,374.
- TALL 240x360: origin104,44; right/bottom344,404.
- APPLY CUSTOM FROM SD: reads pcm4-tests/stage6/safe-area/custom.conf.

The custom file format is exactly:

```
PCM4SAFE1
104 44 240 360
END1
```

Four decimal integers mean X Y WIDTH HEIGHT, in the original 448x448 source
coordinates. Use a newline at the end and no leading zeros. Both the menu writer
and native reader validate positive dimensions, canvas bounds and every corner
against the assumed center224,224/radius224 aperture. This is a mathematical
constraint, not physical bezel calibration or validation of ACC warning states.

The menu atomically replaces /mnt/app/root/pcm4-projection/safe-area.conf,
temporarily remounting /mnt/app writable, then syncing/remounting read-only.
This calibration file is separate from the existing preference database. No DB
keys or Java classes are changed by the calibration actions.

Disconnect/reconnect CarPlay after selecting a rectangle. The hook reads the
configuration when it first evaluates that session and holds the geometry until
full teardown/new connection. Changing a setting does not resize an active stream.
A full PCM restart is only needed for the initial binary upgrade, or if the
phone/head unit retains the old session despite a disconnect/reconnect.

CarPlay also supports live selection among multiple view areas advertised at
connection time. This build still declares one view area, leaves
viewAreaTransitionControl=false and does not add live preset selection. The
existing updateViewArea command carries a viewAreaIndex, not new rectangle
coordinates. Live preset switching needs a separate adapter/control integration
and phone validation; editing custom.conf is not a live resize command.

Missing configuration uses the compiled default74,74,300,300. Invalid, oversized,
partial or nonregular configuration also falls back to that default. The native
read is bounded96bytes and nonblocking; it does not affect frame handling.

/tmp/pcm4-safe-area-active is one overwritten bounded diagnostic record with PID,
rectangle and source (config/compiled-default/invalid-config-fallback). It records
the last constructed successful advertisement, not proof of a currently running
renderer, live connection, phone acceptance or visual placement. It is never used
as a watchdog input. Status prints the selected file separately so a pending
change can be distinguished from the last advertisement.

## Validation

Host ASAN/UBSAN tests cover actual descriptor values, unchanged448x448 video size,
session latching/reconnect reload, malformed geometry/default fallback and FIFO
rejection. Installer tests cover both presets, custom validation, unchanged
binaries during preference writes and the existing Stage6/7 recovery flow.
The QNX build and saved-firmware import check are offline checks; the feature
still requires a vehicle test. The PATCH card was not mounted during packaging.
