# Install the CarPlay cluster override through M.I.B.

This guide covers the public v0.4.2 wired SD installers. In the regional GEM
menu, **Install Wired CarPlay + Alt Screen** adds the CAR settings page.
**Install Alt Screen without CAR page** provides the same cluster override
with settings in GEM. Internal `stage6` and `stage7` names identify the two payloads.

Use the card for your exact PCM4 train and MU. The release supports CN
`MHI2_CN_POG11_K0816` / MU0815, EU `MHI2_ER_POG11_K5126_1` / MU1394,
and US `MHI2_US_POG11_K5186_1` / MU1476. The archived v0.4.2 installers
passed offline checks. USB projection and display rendering still need
validation on the matching car. [Download the latest wired release](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/latest)

## 1. Establish M.I.B. access

The unit must already have working Green Engineering Menu (GEM) access and the
M.I.B. SD1 launcher. These project installers do not install that launcher.

- [M.I.B. — More Incredible Bash](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash)
  supplies the menu/script framework. Follow its
  [SD preparation and installation guide](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash/wiki/Prepare-M.I.B-SD-card-%26-install-M.I.B)
  for the version compatible with your unit. Its setup is a separate operation.
- The [Porsche US POG11 MU1476 AIO repository](https://github.com/harman-f/MHI2_US_POG11_K5186_1-MU1476-AIO)
  documents the historical firmware used for this port. The inspected AIO installs
  the launcher and enables GEM. Its supported-train list controls compatibility;
  a matching `POG11` prefix alone is insufficient. Use that repository's procedure
  if separately performing a compatible firmware update.

On the documented PCM4 layout, open GEM from the home screen using **CAR + TUNER**.
The AIO repository documents this combination; other panels/brands use different
controls. Confirm that the existing M.I.B. menu opens before using this package.

Keep the original unit backup and the existing SD files on a computer. Use stable
vehicle power during installation and retain a recovery route for your unit.

## 2. Prepare the runtime card

1. Use a full-size SD card with an MBR partition table and FAT32 filesystem for
   this tested workflow. Leave its write-protect switch unlocked. The M.I.B.
   upstream guide also specifies FAT32 and a full-size card.
2. Download the wired ZIP matching your train and MU, together with
   `SHA256SUMS.txt` from the same release. [v0.4.2 assets](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/tag/v0.4.2)
3. Verify the accompanying ZIP checksum on the computer. On macOS, for example,
   run `shasum -a 256 package.zip` and compare it with the supplied checksum.
4. Extract the v0.4.2 ZIP directly to the card root. It contains `esd/`,
   `pcm4-tests/`, and `README-INSTALL.md` at the archive root.
5. Check that the following paths exist directly on the SD:

   ```text
   apps/
   config/
   esd/Launcher-sda0.esd
   esd/scripts/pcm4-stage6-install-all.sh
   esd/scripts/pcm4-stage7-install-all.sh
   mod/custom.sh
   pcm4-tests/stage6/full/manifest
   pcm4-tests/stage7/full/manifest
   README-INSTALL.md
   ```

6. Use the prepared runtime card through GEM. Keep `Swdlautorun.txt`,
   `metainfo2.txt`, and other firmware update files on the separate
   firmware or M.I.B. setup media.
7. Where supplied, verify `SHA256SUMS` against the extracted files or card.
   On Linux, run `sha256sum -c SHA256SUMS` from the directory containing it.
   Eject the card normally after copying finishes, then insert it in **SD1**.

The SD must be writable for installation logs, state and recovery exports. The
project entry wrapper includes the QNX SD-write setup; an `errno=30` or another
write failure is an installation failure, not a reason to skip diagnostics.

## 3. Choose one installation

Open **PCM4_CN_Wired_CarPlay**, **PCM4_EU_Wired_CarPlay**, or
**PCM4_US_Wired_CarPlay** in GEM. The display may render underscores as spaces.

| Install action | Result |
| --- | --- |
| **Install Wired CarPlay + Alt Screen** | Cluster override and a CarPlay settings page under CAR |
| **Install Alt Screen without CAR page** | Cluster override with settings in GEM |

1. Run **Back up CarPlay recovery files** and copy the exported folder to your
   computer. Then select one install action from the table. Both work from
   stock or a recognized earlier project installation.
2. Leave the card inserted until the action finishes. Success
   requires the project action's final **PASS**; a generic M.I.B. completion
   banner alone does not establish success.
3. The action verifies payloads and existing identities, preserves stock files,
   installs the chosen Java addon and native components, and enables automatic
   startup. It exports recovery files to `pcm4-tests/backups/` on SD.
4. If it reports a live renderer or a retained lock from an older installer,
   fully restart PCM and retry. For an unknown-file or integrity error, keep
   the error and the backup for review.
5. After **PASS**, perform a **full PCM restart** using the documented method for
   your unit. Switching the screen off is not proof of a full process restart.
   Restart loads the replaced hook and Java classes; the installer does not
   restart PCM automatically.
6. Reconnect wired CarPlay after PCM has started. Start navigation and select the
   instrument cluster's navigation/map page. Check the main PCM CarPlay screen
   and the cluster independently.

An existing preference profile survives an upgrade, including an intentionally
disabled override. Under the without-UI menu, open **PCM4_Override_Options** and
select **Override - ON** if needed, then reconnect CarPlay. A fresh profile is
initialized automatically; no separate enable/install sequence is required.

## 4. Change settings

The GEM options provide map plus instructions, map only, instructions only,
speed-limit display, ETA, turn-card placement and safe-area presets. Settings
requests use the Java storage worker, so restart after installation before
trying them. Reconnect CarPlay to apply connection-advertised preferences.

With the native UI installation, open **CAR > vehicle settings > CarPlay settings**.
That page is the additional UI; it does not replace the cluster page. If it is
missing, collect logs rather than treating install PASS as proof of UI rendering.

The tall preset is **240 × 360 at (104,44)** on the 448 × 448 video canvas.
Existing geometry preferences survive upgrades. For calibration and custom
settings, read [safe-area configuration](../wired/installer/SAFE_AREA.md). Menu coordinates
are video pixels, not millimetres or the center screen's touch coordinates.

Once installed and restarted, automatic projection uses files on PCM, so the SD
is not required for ordinary projection. Keep it inserted while using GEM
project actions or collecting diagnostics. Back up its recovery exports to a
computer after installation.

## 5. Check a run and collect evidence

Use **Installed status**, **DB status** where available, and **Collect diagnostic
logs**. Project action logs and collected runs are under `pcm4-tests/logs/`.
M.I.B.'s own backup/log folders are separate; preserve those too when relevant.

Check initial startup, phone disconnect/reconnect, a full PCM restart, settings
persistence, and operation beyond the previous disappearance interval. Record
when you manually reconnect: that can replace the CarPlay owner and renderer,
so boot elapsed time is not necessarily one renderer's uninterrupted uptime.

If the override disappears, collect before restarting when possible. Return the
whole new run directory, not just the final PASS line. A functioning decoder,
Java readiness and a visible cluster surface are distinct observations.

| Symptom | Next action |
| --- | --- |
| New menu absent | Confirm SD1, root-level `esd/Launcher-sda0.esd`, and the installed SD launcher; leave/re-enter GEM or restart PCM |
| Read-only SD / log creation failure | Stop; preserve the error and check the runtime card/filesystem and SD-write setup |
| Hash mismatch / unknown existing edit | Preserve files and original backups; investigate the exact mismatch |
| DB worker absent | Full restart after installation, then DB status and diagnostic collection |
| Install PASS but no cluster image | Check override preference and the cluster map page; reconnect and collect logs |
| CAR settings page absent | Confirm the with-native-UI choice, restart, then collect the CAR page result and logs |

## 6. Disable or restore stock

**STOP / DISABLE override** stops current rendering and automatic operation.
To restore stock, choose **Restore Stock CarPlay Files** in the regional menu,
wait for **PASS**, and fully restart PCM. If a wireless test is staged, reset
it from the matching wireless card and restart before running wired restore.

Both restore actions cover recognized earlier project stages and restore the
verified stock `dio_manager` and `lsd.sh` files. They remove/archive the project
addon and runtime files while preserving recovery copies and SD logs. The small
project database values remain inert; OEM user settings are not reset. Missing
originals or unknown binary edits cause refusal rather than guessed recovery.

This restores this project's changes. It does not downgrade firmware, uninstall
M.I.B./the AIO, or reverse other modifications. For exact installed paths and
recovery behavior, see the [complete installer reference](../wired/installer/COMPLETE_INSTALL.md).
