# Porting the wireless CarPlay stack to a region

Since 2026-12-17, the A21 wireless CarPlay stack (developed on CN K0816 /
MU0815) is built from shared parts plus one config per region:

```
python3 wireless-us/package_region.py --region all OUTPUT.zip          # universal card (release)
python3 wireless-us/package_region.py --region <region> OUTPUT.zip [--compare REFERENCE.zip]
python3 wireless-us/package_region.py --region all --activate <region> UNIVERSAL.zip OUTPUT.zip
```

The release is one universal card for every region (see "Universal card"
below). The single-region cards are still built for tests and comparisons;
`--activate` writes the SD tree that `pcm4-select/select.sh` leaves for one
profile, so the region gates can run on it.

Four regions exist:

- `mu0815` (CN K0816) is the reference region.
- `mu1476` (US K5186_1) is the first port.
- `mu1502` (CN P1502) runs the US stack (r6e).
- `mu1394` (ER K5126_1, label EU) is the US stack relinked (r6f).

From 0.7.5 a profile id is the MU only. Until 0.7.4 these four were
`cn-k0816-mu0815`, `us-mu1476`, `cn-p1502-mu1502` and `er-k5126-mu1394`; older
cards, release folders and install records keep those names. The id names the
conf file, the card and the universal card's profile folder, and is written to
the install record and region.conf; nothing on a unit compares it, so a unit
installed under an old id upgrades, restores and is recognised as before. The
train and the market stay in each conf as data (`train=`, `label=`).

Only CN K0816 has run on a car.

The configs are in `wireless-us/regions/`:

- `shared.conf` holds the components that every region uses.
- `<region>.conf` holds the base card, the factory identities, the region-built parts, the switches and the HMI add-on.

The packager rejects:

- unknown or duplicate keys;
- values outside `[A-Za-z0-9_./:+,@=$-]`;
- any input whose sha256 differs from the config;
- a base card whose `factory.sha256`, SI image, stock `dio_manager` or `airplay210.profile` is not the configured one.

A CN fix whose US counterpart could not be pinned offline is switched OFF for that region and explained below. No address is guessed.

## Inventory of the A21 card

### Shared: one file for every region

| Card file | Source | Why it is shared |
|---|---|---|
| `wireless-daemon` | `shared.conf` daemon (`add4e0e4`, the A21 build) | It has no firmware addresses. CN strings appear only in env names. |
| `libpcm4-carplay.so` (wireless Alt Screen) | `shared.conf` alt_screen_lib (`bea43c9c`, A21 r3; `0dac43af` without cluster zoom) | One build for every region: repo `native/` (A15 paired stream-111 bridge, A16 teardown, A21 r3 cluster map zoom) with the `airplay_profiles[]` table. The row is chosen by the sha256 of `libairplay.so` (CN `193a4fd9`, EU `816f1fa8`, US `bd0fff7f`); every entry's first two instruction words are checked before it is patched; an unknown library gets no hooks. |
| `libcarplay_hook.so` | `shared.conf` hook (`b155d1f3`) | AAC is chosen at run time: Cinemo when the firmware exports it, otherwise `libnvmedia_audio.so`. The dio second-finger site is a two-row table (CN and US), and each row is checked word by word before use. |
| `wireless/libsi_adapter.so` | `shared.conf` si_adapter (`42434ca2`) | It finds the SI by its cave header. The state-18 release is limited to MU0815 by that header. |
| `pcm4-vdata`, `pcm4-iap2-vehicle`, `pcm4-exlap-probe` | `shared.conf` | They have no firmware addresses. The US `libiap2client` (`e40135a7`) exports the same 65 symbols as CN. |
| `boot.sh`, `carplay-child.sh`, `pcm4ac-crash-evidence.sh`, `pcm4ac-firewall.awk`, `pcm4ac-firewall.rules`, `collect-evidence.sh`, `qnx-tools.sh`, `saved-profiles.sh`, `pcm4ac-iap2-align.sh` | `wireless-us/` | Region values are read from `pcm4-wireless/region.conf`. |
| `runtime.sh` | `wireless-us/runtime.sh` | Its log label and fallback firmware train come from `region.conf`. Without that file it behaves exactly as CN A21. |
| `pcm4ac-firewall.sh` | `wireless-us/pcm4ac-firewall.sh` | Saved-firewall open/close (`cn-firewall-saved.sh` before 0.7.0). |
| `saved-readback.sh`, `promotion-check.sh` | `wireless-us/promotion-check.sh` | Same script, installed under two names. |
| `saved-pf/pcm4-carplay-pf.conf` | `wireless-us/pcm4ac-firewall.rules` | Saved CarPlay anchor. Every line of `saved-pf.sha256` is recomputed from the card's bytes. |
| `entry.sh`, `manage.sh` | `wireless-us/` | GEM entry and manager. |
| `carplay.sh` | `wireless-us/` | One-press GEM actions (0.6.1): install or upgrade, Alt Screen only, restore stock, status. Card only. |
| `identity-check.sh` | `wireless-us/` | Firmware identity check used by `boot.sh` at every boot and by `pcm4-select/select.sh`. |
| Feature markers | `MARKERS` in `package_region.py` (A21 texts) | `pcm4ac-hmi-callback` (the HMI helpers' enable switch) and `pcm4ac-media-receipt` are required. The rest are informational. |
| `dio_owner_exec`, `mdns_probe`, `pcm4-verify`, `si_startup`, `wireless_autoconf`, `wireless_runtime`, `dispatch/*` | Base card | Already identical in the US 12-15, CN 12-15 and A21 cards. |

### Region config: same file, region values

| Item | CN | US |
|---|---|---|
| Base card | 12-15 CN saved-firewall `f6e0b77a` | 12-15 US saved-firewall `1998323e` |
| Factory btstack / SI / libairplay | as `package.py` CN_FACTORY | `e33dbac4` / `0d3377cc` / `bd0fff7f` |
| Stock / wired dio_manager | `c5e2503c` / as CN | `0d81a218` / `1186dc88` |
| SI image on the card | `826b3c11` (mu0815 layout) | `3d8a3977` (mu1476 layout) |
| airplay210.profile | `b605f3e3` | `573f0ee2` |
| Stock iap2.cfg (build-time check) | `55a4dcc3` | `b85b22a0` |
| iAP2 driver | `7149a3e7` | `7b9a1a6b` |
| Log label / fallback train | CN / MHI2_CN_POG11_K0816 | US / MHI2_US_POG11_K5186_1 |

### Region-built: same recipe, region binary

| Item | CN | US |
|---|---|---|
| `wireless/btstack` | Graft blob `e57da02f` on CN stock: `eb0c24fc` (reproduces A21 exactly) | Same blob on US stock: `7996e930` (hook_va 0x11ecf0, eir_va 0x12a730) |
| HMI add-on | stage6 `6b8b9d3a`, stage7 `7c5740cc` (A21 r3: A21 `e63e56c6`/`e86b1279` plus cluster map zoom) | stage6 `d9166796`, stage7 `ac501c59` (A21 r3: r2 `6d710c3d`/`e0b2919c` plus cluster map zoom; PatchUsSmi re-pins six terminalmode classes) |
| Wired `libpcm4-carplay.so` (stage6/stage7 `full/`) | `a8b05d77` (v0.4.2 `8634c088` plus cluster zoom) | `78b7174f` (v0.4.2 `3375cb6a` plus cluster zoom) |
| `identity.manifest` (generated) | CN profile `dec01595` (r2 `f19c3b87`) | US profile `22497f73` (r2 `8f3877f6`) |

### Generated on the card

- `pcm4-wireless/region.conf` holds only runtime switches and names (`region`, `label`, `train`, `mu`, `si_layout`, `aac`, `si_state18_release`, `touch_second_finger`, `iap2_align`, `alt_screen_wireless`, `hotspot_iface`, `vdata_port`). It contains no identifiers.
- `pcm4-wireless/pcm4ac-build` is the feature marker.
- `pcm4-wireless/identity.manifest` is the profile's firmware identity (below), installed with the payload.
- `collect-evidence.sh` copies `region.conf` to `region.txt`, plus the `Region:` line of `pcm4-select/detected.txt` on the universal card.

## US status of every CN fix

| CN fix | US | Evidence |
|---|---|---|
| A8/A9 admission and bounded drain | ON | Daemon and SI adapter logic. The SI publish layout was verified in the patched US SI at 0x167b04 (`e5940c44 e2841e23 e3a02001 eb0075b4`). |
| A10 HMI settle (3.5 s) | ON | SI adapter and HMI add-on (US jar). |
| A13/A14 AAC | ON (nvmedia) | Neither train ships Cinemo AAC. The US `libnvmedia_audio.so` (`990767b2`) exports the same 12 NvMediaAudio* wrappers as CN (masked compare). |
| A15 Bluetooth reconnect, shared policy store | ON | Daemon and boot.sh. |
| A15 wireless Alt Screen | ON | Unified `libpcm4-carplay.so` `0dac43af`. The US row (entries 0x25ab4, 0x1ef54, 0x23fb8, 0x21f78, 0x23860, 0x1be90, 0x25be0; crypto 0x2a2fc, 0x2e804, 0x2e500, 0x2e4b8) is the verified US wired row; `validate_pcm4_hooks.py --expected-hash bd0fff7f…` passes (static gate, 4 crypto offsets). The hook's alt-bridge check accepts the redirects at the US `airplay210.profile` slots (fp6 0x23fb8, fp7 0x23860, fp9 0x21f78: `ldr pc` with bytes 8..15 kept, no partial overlap). `tests/test_pcm4_hook.c` runs `paired_wireless_test` with the CN and US rows. Wired Alt Screen (v0.4.2 `3375cb6a`) is untouched. |
| A16 GPS layout guard, touch ranges, PCM4 teardown | ON | The hook resolves libutil through its own handle (US vector path). |
| A17 HMI refusal to SI, new-device popup | ON | US jar (BTDSIController and the other terminalmode classes re-pinned). |
| A17 / A20r5 SI state-18 release | OFF | The US kick (0x1808e0) skips event 19 only when the word at +88 equals 1, and the US child-stopped callback (0x180ff8, called from dispatcher 0x166704 like CN 0x1657bc) stores 2 and then kicks. Setting the byte to 1, as the CN release does, would block event 19. `si_native.c` gates the release with `si_guard_is_pcm4_mu0815()`; `test_si_region_gate.c` covers CN, US and unknown headers. Rechecked 2026-12-17 (objdump of the stock SIs): CN kick 0x17fb30 `ldrb r2,[r5,#88]; cmp r2,#0; beq skip` and reset 0x17f9f4 `strb r3,[r5,#88]`; US kick 0x180ab0 `ldr r2,[r5,#88]; cmp r2,#1; beq skip`, US reset 0x180980 `str r3(=0),[r5,#88]`, US 0x180ff8 `mov r3,#2; str r3,[r0,#88]; b 0x1808e0`. The US reset leaves the word at 0, which lets event 19 through, so the CN wedge cannot form there: not needed on US. A wedge with another cause is a car-test item (plan step 3). |
| A18-A21 iAP2 overlay, vehicle data, EAP, motion, car name, dashboard | ON | The US and CN mm-ipod use the same `-d iap2,config=/etc/mm/iap2.cfg,…` launch. The US driver has the same config keys, and the US stock iap2.cfg has the same sections; it differs only in identity, `logoff` and `[commands]`. `test_region_iap2_align.sh` runs the whole align suite on the US stock file. |
| A20 second finger from dio_manager | ON | US `sendTouchScreenHIDReport` at 0x15a0c0 matches CN 0x15aee8 (140 words, no masked differences). US call site: add 0x15a264, bl 0x15a268 → PLT 0x113488, return 0x15a26c; element-0 loads at 0x15a2c0/c4/d8/e0. US `HIDSingleTouchScreenFillReport` at 0x60b5c is the same 8 instructions as CN. The hook checks all eight words before using the site. |
| A20r5 live Wi-Fi stop on RFCOMM handover | ON | Daemon. |
| A20r6 stale device-gone, PCM delete forgets the phone | ON | Daemon and HMI. |
| 0.6.15 wireless CarPlay audio boot hand-back | ON from 0.7.5 | `boot_audio_handback=on`, add-on `3e889cab` (`PatchBootAudio` on the MU1476 classes; `TMDeviceControl` pin `1138e420`). `LastmodeHandler` (`b68f9737`), `StartupState` (`7b74b11c`), `AudioManager`, `TerminalModeBapCombi$AudioStateListener` and the `TerminalMode` / `TerminalModeAudio` entries of `hmi_startup.json` (lastmode 43, lastmode_audio 48, audio depends on the TerminalMode component) are the same in the MU0815, MU0816, MU1101, MU1394, MU1476 and MU1502 HMIs. Off until 0.7.4. |
| 0.6.16 pairing window | ON | Every profile. US/P1502/ER share the US jars: the two newly hooked stock classes (`SDSHMIListener` cd8d70f1, `BTDSIController` ce301d62) and every other stock class the US jars replace are byte-identical in the US, P1502 and ER stock jars (checked 2026-12-20). The daemon gate is region-neutral. |
| Native PF order | ON | The US and CN startup network/PF sections are identical; they differ only in REGION/supplier, icu, displaymanager and mnand. |
| Pairing retry | ON | Applies to any PCM4 (no Java settings server). |
| Media receipt | ON | GEM and runtime logic. |

## Universal card

`package_region.py --region all` builds one card for CN and US
(`private/releases/pcm4-wireless-release-2026-12-16/universal-a21-r4/`; r3 and r2 in `universal-a21-r3/`, `universal-a21-r2/`):

- Files that are byte-identical in both region builds are on the card once,
  in place.
- Files that differ (the wired v0.4.2 payloads, the installer identity
  scripts, `known-variants.manifest`, the HMI add-ons, the SI image, the
  grafted btstack, stock `dio_manager`, `airplay210.profile`, the saved PF
  profiles, `factory.sha256`, `payload.sha256`, `region.conf`,
  `identity.manifest`: 35 per profile since r4, when the wired library became
  the shared one and moved to the common tree) are only in
  `pcm4-select/profiles/<profile>/files/`, listed with their sha256 in
  `overlay.sha256`. The region READMEs are in the profile directories.
- One GEM screen, `PCM4_CarPlay`, with `PCM4_CarPlay_Advanced` (see "GEM
  (0.6.1)" below). Every PCM4 wrapper except "Verify SD1 writes" runs
  `pcm4-select/select.sh wireless <action>`; "Check firmware profile" runs
  only the check.

`select.sh` runs on MMX (through `on -f mmx` from RCC). It checks the unit
against every profile's `identity.manifest`:

- A profile matches only when every row holds. With no match, or more than
  one, it prints `REFUSED`, changes nothing, and writes
  `pcm4-select/detected.txt` with every row's `match`, `MISMATCH` (with the
  actual sha256) or `MISSING` for each profile. Train names are never used
  to choose; `profile.conf` holds only the label.
- With one match, the first line is `Region: <label> (<profile>)`. It checks
  the whole overlay list and every source on the card, copies the files that
  differ into `pcm4ac-kit/` and `pcm4-wireless/` (copy, verify, rename),
  removes files that only another profile has, and then runs the unchanged
  region entry script. On RCC the action goes on only if the MMX check wrote
  "Region files for … in place".
- The other profile's files are never in the active trees, so `manage.sh`
  and the wired installer cannot copy them to the unit.

`boot.sh` repeats the identity check at every boot before it lets the
wireless runtime start (`identity_holds`). Any differing or missing file (for
example after a firmware update) keeps that boot on the factory/wired
services; `runtime.log` names the files and the time the check took. The
peer service waits for the check (up to 90 s). The native libraries keep
their own checks (libairplay sha256 and instruction words; SI cave header;
dio site words).

### Identity files per profile

Kinds: `need` (must exist and match), `opt` (may be absent; if present it
must match), `hmi` (`/mnt/app/eso/hmi/lsd/lsd.jxe` replaces the path when
`development_activated` is set), `iap2` (while the per-boot overlay is
active, its saved stock copy `/ramdisk/var/run/pcm4-iap2/iap2.stock.cfg` is
checked).

| Kind | Unit file | Why | CN | US |
|---|---|---|---|---|
| need | `/mnt/app/eso/lib/libairplay.so` | Hooked (Alt Screen, offsets) | `193a4fd9` | `bd0fff7f` |
| need | `/mnt/app/armle/lib/libnvss_video.so` | Wired renderer | `5aa4c683` | `58d19e12` |
| need | `/mnt/app/root/lib-target/libnvmedia_audio.so` | Wireless AAC (hook) | `65cc2117` | `990767b2` |
| need | `/eso/lib/libutil.so` | GPS layout guard (hook) | `a550e4a0` | `a48045e4` |
| need | `/mnt/app/armle/usr/sbin/mm-ipod` | iAP2 overlay | `de99a7f4` | `d5af4a34` |
| need | `/mnt/app/armle/lib/dll/ipod-drvr-iap2.so` | iAP2 overlay | `7149a3e7` | `7b9a1a6b` |
| need | `/mnt/app/armle/usr/lib/libiap2client.so.1` | pcm4-iap2-vehicle | `c33021b2` | `e40135a7` |
| hmi | `/ifs/lsd.jxe` | HMI add-on classes are pinned to it | `a6f22e64` | `1eccb000` |
| need | `/mnt/app/eso/bin/apps/btstack` | Replaced by the dispatcher | factory `641629de` or dispatcher `027bf800` | factory `e33dbac4` or `027bf800` |
| need | `/mnt/app/eso/bin/apps/smartphone_integrator` | Replaced by the dispatcher | factory `33ec5439` or dispatcher `12386705` | factory `0d3377cc` or `12386705` |
| opt | `/mnt/app/root/pcm4-wireless/wired/{btstack,smartphone_integrator}` | Saved factory services | factory | factory |
| need | `/mnt/system/etc/pf.conf`, `pf.ecm0.conf`, `pf.mlan0.conf`, `pf.ppp0.conf` | Saved firewall | stock or saved (card `saved-pf/`) | stock or saved |
| need | `/mnt/app/eso/bin/apps/dio_manager` | Wired patch; wireless preload | stock `c5e2503c`, wired `6321ba7b` | stock `0d81a218`, wired `1186dc88` |
| need | `/mnt/app/eso/hmi/lsd/lsd.sh` | Wired patch | stock `9fc01988` + known variants | same + US variants |
| opt | `/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar` | Add-on | known variants + this card | known variants + this card |
| opt | `/mnt/app/root/pcm4-projection/*` | Wired install | known variants + this card | known variants + this card |

r6b: `/etc/mm/iap2.cfg` is no longer a row. It is a config on writable flash that can differ per car on the same firmware (the CN test car has `6e9233c3`, the update image `55a4dcc3`); the overlay is built in RAM from whatever stock copy the car has.

The wired rows take every value of the region's `known-variants.manifest`
and both `full/manifest` files, so a unit with any wired install that the
wired installer accepts still matches. Neither train has Cinemo
(`libNmeSDK`); it is not listed. The full lists are in the profile's
`identity.manifest`.

Tests: `wireless-us/test_universal_card.py` (selection, refusal per row,
RCC hand-off, boot gate), the region gates run on `--activate` output.

## Cluster map zoom (A21 r3)

While CarPlay's map is on the cluster's map page (Alt Screen, wired and
wireless), the cluster's own map-menu manual zoom zooms the CarPlay map:
right roller press, map menu, untick Auto zoom, "Man. zoom", press (the scale
flashes), turn, Back. The roller's page switching is not touched. Same idea
as fifthbro's PCM5 feature.

The cluster sends BAP NavSD MapScale_SetGet. The stock HMI handles it in
`BAPIndicationHandlerNavi.processMapScaleSetGet`, which calls
`de.audi.tghu.navi.app.cluster.CombiBAPListener.setMapScale(int steps)` (not
overridden by `CombiBAPListenerPCore`). Stock: zoom the cluster map context
by `steps` (context `400476`), set auto zoom off (sysconst 4445), then
`updateMapScale()`, which sends the MapScale_Status reply.

| Part | What it does |
|---|---|
| `wireless-us/hmi/PatchClusterZoom.java` (`build-region-hmi.sh`, after PatchVehicle) | Takes the region's stock `CombiBAPListener` (pinned: CN `2573356e`, US `4a74fb1b`; class version 46), compares the whole `setMapScale(I)V` body instruction by instruction, and inserts at its entry: `if (ClusterZoom.scale(steps, autoZoomSetting, autoZoomActive, mapScale == null ? -1 : mapScale.getValue())) { updateMapScale(); return; }`. The stock body follows unchanged. Class version 48 (Java 1.4), BasicVerifier, `-Xverify:all`. `ProjectionBridge` (pinned `ee42bb42`, the same in both regions) gets `public static boolean pcm4ClusterOwned()` = `CONTEXT > 0 && !stopped && ready && latest != null && navigation(latest.mapped)`: Alt Screen configured, its cluster marker fresh, no collision stop, and the cluster showing a navigation page (72..77). |
| `wireless-us/hmi/ClusterZoom.java` | `scale()` never throws. It takes the steps only when the switch is on (`zoom=0` in `/tmp/pcm4-flags-state` turns it off; default on), `steps != 0`, the cluster owner check holds and the step record was written. Each request: one cumulative record `PCM4ZOOM1\n<epoch> <seq> <total> <step>\nEND1\n` in `/tmp/pcm4-cluster-zoom` (written to `.new`, renamed, in-place fallback; clamped to ±8 per request) and one line in `/tmp/pcm4-cluster-zoom.log` (≤32 KB, restarts when full): time, steps, step, auto-zoom setting and active, old scale, new scale (same when consumed, `stock` otherwise), switch, cluster, consumed, result, seq. Numbers and fixed words only. |
| `native/pcm4_zoom.h`, `pcm4_command.c` | The command worker reads the record every 50 ms, only while its gate is open: an owner session, Alt Screen shown and acknowledged (`shown_ack`), no STOP pending. The first record after the gate opens is the baseline. New records add their delta (a new epoch, i.e. HMI restart, or a lower seq uses the record's own step). At most 8 pending steps (more are dropped and counted); a reversal clears the queue; one step every 60 ms; unsent steps expire 500 ms after the last input. The queue is cleared on a new owner, hide, cancel or a closed gate. |
| `native/pcm4_airplay_hook.c` | `dispatch_zoom` sends `changeMapZoomLevel {uuid: <our cluster UUID>, zoomDirection: 1 for steps > 0, 0 for steps < 0}` with `AirPlayReceiverSessionSendCommand` to the retained owner session, i.e. only to our cluster display. `/mnt/app/root/pcm4-projection/cluster-zoom-invert` containing `on` flips the direction. `zoom_configure` turns the feature on only for the reviewed receivers (CN `193a4fd9`, US `bd0fff7f`) and only when the send entry resolved; otherwise it logs `PCM4: cluster map zoom off for <firmware> (receiver not reviewed for changeMapZoomLevel).` and trace `cluster-zoom-off`. EU and any other row stay off. |
| Wired library (r3; replaced in r4, see "Wired uses the shared library") | The region's wired v0.4.2 tree (US `pcm4-stage6-project` rebuilds `3375cb6a`, CN `cn-k0816-native` rebuilds `8634c088`, both byte for byte) plus only the zoom code (`tools/patch_wired_cluster_zoom.py`, `pcm4_zoom.h`, the zoom worker in `pcm4_command.c`): US `78b7174f`, CN `a8b05d77`. The v0.4.2 libraries stay known variants. |
| Wireless library | Unified `bea43c9c` (the same tree without the zoom changes rebuilds `0dac43af`). |
| Switch | CarPlay settings page, "Cluster map zoom" (zh-CN 仪表盘地图缩放, zh-TW 儀錶板地圖縮放), default ON, the fourth switch (11 rows). The keeper (`pcm4ac-iap2-align.sh`) applies `zoom=0|1` as `/mnt/persist/pcm4-wireless/cluster-zoom.disabled` and publishes `zoom=` in `/tmp/pcm4-flags-state`. It takes effect at the next zoom request. |
| Evidence | `cluster-zoom.txt` in Collect Wireless Evidence: switch, the last 200 log lines (shape-checked), the last record and the hook's zoom traces (`cluster-zoom-on/off`, `zoom-request`, `zoom-send`, `zoom-cleared`, `zoom-completion`). |

The cluster is never left waiting: a consumed request still runs the stock
`updateMapScale()` (MapScale_Status with the unchanged scale and auto-zoom
state); every other request runs the stock method unchanged, which ends in
the same call. Auto zoom unticking (`setMapScaleSetting`) is stock.

Tests: `ClusterZoomTest` (patched stock `setMapScale` on the real stock
classes with a recording `CombiBAPServiceNavi`: reply after every request;
record and clamp; owner, switch, zero-step and write-failure gates; bounded
log; `pcm4ClusterOwned`), `Stage7FlagsTest` (fourth switch, 11 rows),
`tests/test_pcm4_zoom.c` (parser, mapping, invert, pacing, bound, reversal,
expiry, baseline), `tests/test_pcm4_command.c` (no owner, baseline, queue,
bound, hide and cancel clearing), `tests/test_pcm4_hook.c` (region refusal,
EU and missing send off, command content, reader), `test_iap2_align.sh`
(keeper `zoom`).

## Wired uses the shared library (A21 r4)

The wired Alt Screen library (`pcm4-tests/stage6/full/` and `stage7/full/`
`libpcm4-carplay.so`) is now the unified wireless library `bea43c9c`, one
file for both regions (`package_region.py` `replace_wired_lib` refuses any
other: `wired_lib` must equal `alt_screen_lib`). It picks its offsets by the
libairplay sha256 (`airplay_profiles[]`: CN `193a4fd9`, US `bd0fff7f`, EU
`816f1fa8`) and checks the instruction words at every entry, as v0.4.2 did.
The paired (wireless) path runs only with `CARPLAY_DIO_OWNER_MODE=wireless`
and the `cp_pcm4_alt_*` symbols present; the wired launcher sets neither.

Equivalence with v0.4.2 (CN `8634c088`, US `3375cb6a`):

| Check | Result |
|---|---|
| Hook entries and offsets | Identical per region. US: 0x25ab4, 0x1ef54, 0x23fb8, 0x21f78, 0x23860, 0x1be90, 0x25be0; crypto 0x2a2fc, 0x2e804, 0x2e500, 0x2e4b8. CN: 0x25b54, 0x1ef5c, 0x24058, 0x21f80, 0x23868, 0x1be98, 0x25c80; crypto 0x2a39c, 0x2e8a4, 0x2e5a0, 0x2e558. `validate_pcm4_hooks.py` passes for both stock libairplay files. |
| Config and env inputs | Same paths and env names; the strings diff adds only `CARPLAY_DIO_OWNER_MODE`, the init log format and "wireless owner without paired 111 bridge". |
| Non-paired code paths | Same, apart from the deltas below. |

Deltas (all kept, none wired-only): (a) the per-firmware profile table
(same offsets); (b) the paired path, gated by the env above; (c) the A16
deferred `key_session` release (double-free fix, applies to wired too);
(d) log text; (e) the identity-failed trace argument is 0, not errno; (f) an
unused include removed. The r3 zoom code is in the shared library as in r3.

The v0.4.2 archives are untouched. `known-variants.manifest` and
`identity.manifest` accept v0.4.2 (`8634c088`/`3375cb6a`), r3
(`a8b05d77`/`78b7174f`) and the shared library on the unit.

Tests: `tools/test_pcm4_wired_hook.sh` (216 profiles), `tools/test_pcm4_runtime.sh`
(with `tests/test_pcm4_hook.c`), `validate_pcm4_hooks.py` CN and US,
`tests/test_pcm4_hook_audit.py`.

## Cluster turn-by-turn (A21 r4, wireless)

While an iPhone Maps route is active over wireless CarPlay, its next
maneuvers, distances, lanes and time to destination go to the cluster's own
navigation page (the native turn-by-turn page, not the Alt Screen map). The
PCM's own guidance is held back while the iPhone route owns the page and
comes back at route end, disconnect or switch off.

Data path: iPhone iAP2 route guidance (0x5201 route, 0x5202 maneuver,
0x5204 lanes; the wireless daemon identifies RouteGuidanceDisplayComponent
id 16 and the hook sends 0x5200) → the hook's RGD module in dio_manager
(`libcarplay_hook.so` `b155d1f3`, unchanged) → EVT_RGD_UPDATE (0x0020) text
frames on the hook bus (the hook is the TCP client of 127.0.0.1:19810, sends
HELLO and its sticky snapshot on connect; 500 ms send timeout) →
`ClusterTbt` (HMI add-on, the server; reads only, sends nothing) →
`TbtMapper` → `TbtGate` → the stock `CombiBAPServiceNavi` on the factory
navigation dispatcher.

| Part | What it does |
|---|---|
| `wireless-us/hmi/PatchClusterTbt.java` (`build-region-hmi.sh`, after PatchClusterZoom) | Takes the zoom-patched `CombiBAPListener` (must equal `PatchClusterZoom.patchCombi(region, stock)`), compares the whole stock `setCombiService(CombiBAPServiceNavi)` body (log, `combiservice = svc`, `updateAll()`; identical in CN `2573356e` and US `4a74fb1b`; trailing NOP padding ignored), and inserts at entry `svc = ClusterTbt.wrap(this, svc, this.bapDistanceFormatter)`. Adds the `local/pcm4/ClusterTbt*`/`Tbt*` classes (class version 48). |
| `ClusterTbt.java` | `wrap` returns a `TbtGate` around the stock service (never throws; returns the stock service on failure) and starts the daemon reader thread. The reader binds 127.0.0.1:19810 (backlog 1), serves one link at a time (a newer link replaces an idle one, as the hook expects), skips other frame types, rejects bad magic or a payload over 128 KB (closes; the hook reconnects). Each link is an epoch. The latest state is coalesced into at most one job on `Navigation.getInstance().getDispatcher()`; no OEM callback waits on the socket. |
| `TbtRoute.java` | Parses a frame (`@routeguidance`, `key:t:value`; bounded keys, values, lines). A new `route_generation` clears everything; `m<N>_full` replaces a maneuver slot; `route_state 0` clears the route. Malformed lines are counted and skipped. |
| `TbtMapper.java` | The donor mapping (iAP2 maneuver types 0–53 → BAP mainElement/direction, lane angles → BAP lane directions, nearest of ±45° steps, ±180 = 0x72/0x92), up to 3 maneuvers, future types → NO_INFO, `route_state 2` → ARRIVED, no current maneuver → CALC/RECALC/NO_INFO, ManeuverState 0→FOLLOW, 1→DISTANCE, 2→PREPARE, 3→CALL_FOR_ACTION (stock `ManeuverState_Status` constants), remaining time = `time_remaining_seconds` (or ETA − now), ≤ 99:59:59. |
| `TbtGate.java` | While owned, drops the stock writes to RGStatus, DistanceToNextManeuver, CurrentPositionInfo, TurnToInfo, DistanceToDestination, TimeToDestination, ManeuverDescriptor, LaneGuidance and ManeuverState (counted); all other functions pass through. |
| Units | Distances through the listener's own stock `BAPDistanceFormatter.formatDistanceToTurn/ToDestination(m, Distance.getSystemUnit() == 1)` (observed on both stock jars, metric: 50 m → 500/0, 1500 m → 15/1, 12500 m → 130/1); invalid → (−1, 0) as stock. Time: TimeToDestination type 0 (time to destination) in seconds, unit `DateMetric.timeFormat == 10 ? 0 : 1` as stock `setRgTimeToNextDestination`. |
| Release | Route end (`route_state 0`: arrival, cancel, phone disconnect, new identification, hook shutdown), link close or switch off: the gate stops dropping, the stock `setCombiService(gate)` runs again (stock `updateAll()` repaints the PCM's own state), and, if the stock code wrote no RGStatus, the stock route-end set is written (`ClusterTbt.clearRoute`: RGStatus 0, ActiveRGType, TurnTo, distances, time type 15, lanes off, empty maneuvers, ExitView). A state of an older epoch is never shown. |
| Switch | CarPlay settings, "Turn-by-turn in cluster" (zh-CN 仪表盘逐向导航, zh-TW 儀錶板逐向導航), default ON, fifth switch (12 rows). Keeper key `tbt` → `/mnt/persist/pcm4-wireless/cluster-tbt.disabled`, `tbt=` in `/tmp/pcm4-flags-state`. Off closes the socket and releases within ~2 s. |
| Log | `/tmp/pcm4-rgd.log` (≤ 32 KB, restarts when full): numbers and enums only, street names as their length; no position, names or identifiers. Evidence: `cluster-tbt.txt` in Collect Wireless Evidence (switch, shape-checked log lines, hook route traces). |

### Wired add-on: turn-by-turn (r5) and the USB phone address (0.8.2)

Wired CarPlay runs on the stock `mm-ipod` with `ipod-drvr-iap2.so`: two builds
cover all nine firmware versions (CN `7149a3e7`, 739925 bytes: MU0815, MU0816,
MU0818; US `7b9a1a6b`, 740261 bytes: MU1022, MU1101, MU1302, MU1394, MU1476,
MU1502; mm-ipod is 40297 bytes in both). Stock, that driver can neither
declare nor route route guidance: in `iap2_ctrl_msg_table` (CN 0xace80, US
0xacfd0; 12-byte `{name, msgs, count}` records by group byte) group 0x52 is
three zero words, and `ident_info_funcs` (CN 0xa9af0, US 0xa9c40; 24
builders) has none for RouteGuidanceDisplayComponent (parameter 0x1E). Group
0x4E (Device Notifications & Bluetooth Status Notifications; CN msgs 0xae288,
US 0xae3d8) stops at 0x4E0A (count 11), so the driver would drop 0x4E0E
DeviceTransportIdentifierNotification. The add-on adds all of it in memory,
in mm-ipod only, for this boot only; nothing on flash changes.

Why 0x4E0E (0.8.2). A phone that was used over the cable and then unplugged
was dialled only if it was already a CarPlay phone of this car (0.8.0), so a
new phone had to be paired in the pairing window first, and a phone the car
did not dial could sit on Bluetooth without ever offering wireless. 0x4E0E
carries the phone's Bluetooth address (parameter 0) next to its USB
identifier (parameter 1); the iPhone sends it only to an accessory that lists
it in the identification's received messages. The add-on writes it to
`/ramdisk/var/run/pcm4-wireless/usb-phone` (`bt:AA:BB:CC:DD:EE:FF`, removed at
each new identification); the daemon reads and removes it at the wired
release and dials that phone first (`usb_phone.rs`).

Launch. usblauncher starts mm-ipod from a fixed path, so there is no script to
put `LD_PRELOAD` in (as the SI dispatcher does for dio_manager).
`pcm4ac-iap2-align.sh start` copies the stock `/mnt/app/armle/usr/sbin/mm-ipod`
to `/ramdisk/var/run/pcm4-iap2/mm-ipod.stock` and lays a process-manager link
(`ln -sP`, gone at restart) from the stock path to
`/mnt/app/root/pcm4-wireless/pcm4-mm-ipod`. At each plug-in that launcher
checks the copy's size (40297; the boot identity check has matched mm-ipod
itself), adds `libpcm4-iap2-rgd.so` to `LD_PRELOAD` unless `usbid.rejected`
exists, and execs the copy with the same arguments. If the copy is missing or
of another size, or exec fails, it removes its own link and execs the stock
path. Reset removes the link before deleting the launcher.

Preload (`wireless-us/iap2/pcm4_iap2_rgd.c`, `pcm4_iap2_rgd_core.c`). It
acts only in a process whose executable is `mm-ipod.stock`. It replaces no
symbol (everything is local; linked `-z now`) and installs no signal handler.
A thread waits (up to 60 s) for `ipod-drvr-iap2.so` with `RTLD_NOLOAD`. It
then picks the profile by the driver file's size, checks the exports'
addresses against the profile, and every word it will touch against the stock
layout: identification entries 22/23 (base+0xcb70, base+0xabf8), groups
0x50/0x68 (names, counts, flags), group 0x52 all zero, group 0x4E (name,
messages, count 11, flags of 0x4E01 and 0x4E0A), the GOT `ipod_cfg_find` and
`memcpy` slots, and mm-ipod's `ipod_cfg_find` at 0x102f10. Any mismatch:
nothing is patched (logged). Then, each write read back and undone on failure:

| Slot | Patch |
|---|---|
| group 0x52 record | a writable 5-entry table: 5201 RouteGuidanceUpdate, 5202 RouteGuidanceManeuverUpdate, 5204 RouteGuidanceLaneGuidance (flags 2, from the device); the count is written last |
| group 0x4E record (0.8.2) | a writable 15-entry table: the 11 stock records as they are, three empty, 0x4E0E DeviceTransportIdentifierNotification (flags 2, no parameter table); the pointer is written first (with the stock count it reads as the stock table), the count 15 last |
| `ident_info_funcs[23]` (parameter 0x18) | wrapper: stock builder, then `packet_addparam_blob(0x1E, component)`; the component comes from the shared `rgd_hook.c` patcher, with the first identifier from 0x0010 not used by another component; a failed append leaves the stock parameters as built |
| driver GOT `ipod_cfg_find` | `[ident] recvmsgs` gains 0x4e0e and 0x5201,0x5202,0x5204, `sendmsgs` 0x5200,0x5203 (the stock custom-message code declares them); iap2.cfg itself is unchanged |
| driver GOT `memcpy` (last) | receive tap: only the copy returning to `link_get_transport_data`+0x3e0 (base+0x125e8, the received link packet) is parsed; every other copy pays one compare |

The tap parses link packets (control session learned from 0x1D00, duplicate
sequence numbers and SYN/RST/EAK skipped, multi-packet messages reassembled)
and queues 0x52xx and 0x4E0E messages (16 × 8 KB ring, drop-oldest,
counted). 0x1D00 starts a new cycle (and removes `usb-phone`). Rejection, in
two steps, each at once so the driver's retry goes out without it: a 0x1D03
after an append turns route guidance off and writes `rgd.rejected` (0x4E0E
stays); a 0x1D03 of an identification whose received-message list (parameter
7) held 0x4E0E turns that off too and writes `usbid.rejected` (the launcher
runs stock mm-ipod from the next plug-in). The keeper keeps them as
`iap2-rgd.rejected` (copied back to `rgd.rejected` at boot, so the preload
starts without route guidance) and `iap2-usbid.rejected` (no link at later
boots); delete either to retry. The align guard does not blame the iap2.cfg
overlay for them. A worker thread
handles everything else, holding one lock around the shared module and never
across a message into mm-ipod. It decodes with the wireless hook's
`rgd_hook.c`/`rgd_tlv.c` (compiled unchanged). After 0x1D02 it opens its own
`libiap2client` connection, keeping only the `/dev/ipodN` served by its own
process (`ConnectServerInfo`), and sends 0x5200 (2 s × 5, then every 30 s,
until the first 0x520x) and 0x5203 at disconnect. Route guidance is always
started: from 0.8.2 the "Turn-by-turn in cluster" switch is applied by
`ClusterTbt` alone (off: it stops listening, so the add-on's connect is
refused and frames are dropped; on: the add-on reconnects within 10 s and
its first frame is the full current state). EVT_RGD_UPDATE frames go to
`ClusterTbt` exactly as from the wireless hook (connects only during a wired
session; 500 ms connect, 1 s send timeout, 64-frame queue). A 0x4E0E is
decoded on the worker: 12 hex digits (`:` or `-` between pairs) become
`usb-phone` (written as `.new`, then renamed); the log says only "USB phone:
Bluetooth address received", never the address.

`ClusterTbt` (r5) never lets a newer link replace one that has an active
route: the waiting link is served when that route ends.

Files: `rgd.log` (≤ 128 KB, then `.1`; module formats that quote phone text,
like roads, destinations and maneuver descriptions, are never written),
`rgd.state`, `launcher.log`, all in `/ramdisk/var/run/pcm4-iap2`; evidence
in `cluster-tbt.txt` (whether `usb-phone` is present, never its content).
Switches: "Turn-by-turn in cluster" (applied live by the HMI),
`iap2-rgd.disabled` (no link).

Tests: `ClusterTbtTest` (parser: malformed TLV lines, truncation, slot
records, generation reset, route end, bounds; mapper: maneuvers, future
types, roundabouts, lanes, maneuver state, time; the stock formatter's
units; the patched stock `setCombiService` with a recording service; a real
socket: foreign and oversized frames, dedupe, route end replay, phone change,
disconnect, reconnect epochs, newest link wins, bad magic, switch; bounded
numeric log; r5: an active link is not replaced; 0.7.21: the stock function
sync order at route start, maneuver change and route end), `Stage7FlagsTest` (fifth
switch, 12 rows), `test_iap2_align.sh` (keeper `tbt`; r5 launcher link,
two-step rejection attribution, switch independent, unknown size, kill switch),
`wireless-us/iap2/test_pcm4_iap2_rgd.c` (the plan and patch on each
firmware's driver image mapped with its relocations, profile by size, the
other build's profile refused, one stock word changed refused (group 0x50
and 0x4E), failed write undone at each step, group 0x4E: stock records kept,
0x4E0E at 14; 0x4E0E decoding (good, short, long, bad separators, zero,
trailing bytes, no Bluetooth parameter); parameter 7 list check;
link parsing, duplicates, sessions, reassembly, truncation; `[ident]` merge;
component identifier choice; bus header; with `-DRGD_INTEGRATION` the shared
`rgd_hook.c` end to end: 82-byte component equal to edzenis's, 0x5200 frame,
0x5201 → EVT_RGD_UPDATE on a 19810 listener, no road name in the log;
0x4E0E → `usb-phone`, no address in the log; listener closed (switch off)
and reopened: reconnect, first frame is the full state; first rejection
turns route guidance off and keeps 0x4E0E, second turns 0x4E0E off).

## Car name (A21 r2 and region builds)

The car name is chosen in this order:

1. The PCM Bluetooth name exactly as set in the PCM: one printable line of at most 32 bytes, with no quotes or backslashes.
2. If it is still the factory name (`PORSCHE BT ` followed by four letters or digits, any case), the model family is appended: `PORSCHE BT 1234 - Macan`.
3. A renamed Bluetooth name is used as set and never gets a suffix.
4. If there is no valid Bluetooth name, the name is `Porsche PCM <last four hex of the unit BT address> - <family>`.

The family is the first word of the HMI model (`/tmp/pcm4-car-model`), accepted only if it is 911, Cayman, Boxster, Macan, Cayenne or Panamera. It is kept in `car-family`. If there is no family, or the result would exceed 32 bytes, the name has no suffix; the Bluetooth name is never cut.

The name is re-read for each connection. `car-name.disabled` turns naming off. `car-name-bt` is accepted and has no effect. Evidence reports only the source (`factory+family`, `factory`, `custom`, `fallback+family`, `fallback`) and the length.

## Reproducibility

- **Hook.** `CARPLAY_BUILD_STAMP` sets the build ID, which is the stamp plus the git revision and dirty flag. With `CARPLAY_BUILD_STAMP=2026-12-16_1957` and the A21 `pinch.c`, the home tree rebuilds A21 `aa85c1f2` byte for byte. The region hook (`CARPLAY_BUILD_STAMP=2026-12-16_region`) differs only by the US dio site table.
- **SI adapter.** The unmodified tree rebuilds A21 `3a310d44` exactly. `42434ca2` adds only the MU0815 gate.
- **btstack.** The CN rebuild equals A21 `eb0c24fc`.
- **HMI.** `build-region-hmi.sh cn` rebuilds the A21 jars byte-identical.

Home trees are in `~/dev/pcm4-qnx-toolchain/pcm4-region/` (`hook/`, `si-src/`, `bt/`). Staged components are in `private/releases/pcm4-wireless-release-2026-12-16/region-components/` with `SHA256SUMS.txt`.

## CN identity check

Universal card, CN profile activated, compared with `cn-a21-shared` (the
installed payload is what differs on the unit):

| File | Unit | Reason |
|---|---|---|
| `libpcm4-carplay.so` (`0dac43af` vs `99f965f3`) | yes | Unified library: profile table plus lookup; all other functions the same size (`nm -S`); the CN row has the CN offsets and hash of `99f965f3`. |
| `boot.sh` | yes | Per-boot identity gate. |
| `identity-check.sh`, `identity.manifest` | yes | New. |
| `payload.sha256` | yes | Derived. |
| `collect-evidence.sh` | no (card) | Adds the detected region to `region.txt`. |
| GEM menu, wrappers, `pcm4-select/`, `README*.md` | no (card) | One screen for both profiles; region READMEs moved into the profile directories. |

The US profile differs from `us-a21-shared` in the same files plus
`libpcm4-carplay.so` and `pcm4ac-alt-reconnect` (new: Alt Screen ON),
`region.conf` and `pcm4ac-build` (switch text). Wired payloads are
identical in both profiles (CN `8634c088`, US `3375cb6a`).

Earlier, the CN card built by `package_region.py` differed from A21 (`e6c1c839`) only in the following files:

| File | Reason |
|---|---|
| `libcarplay_hook.so` (`b155d1f3` vs `aa85c1f2`) | US dio site row |
| `wireless/libsi_adapter.so` (`42434ca2` vs `3a310d44`) | MU0815 gate; the CN behaviour is unchanged |
| `runtime.sh` | Region label and train from `region.conf` (CN defaults); updated car-name comment |
| `boot.sh` | `iap2_align=off` switch |
| `collect-evidence.sh` | `region.txt`; car-name section (A21 r2) |
| `pcm4ac-iap2-align.sh` | Car-name rule; identical to A21 r2 |
| `region.conf`, `pcm4ac-build` | New |
| `README.md`, `payload.sha256`, `SHA256SUMS` | Derived |

All other files, including the wired area, REGISTRY, BUILD_RECORD, both add-ons, btstack, the SI image, the PF profiles and the markers, are byte-identical to A21.

## CN P1502 / MU1502 (r6e)

Train `MHI2_CN_POG11_P1502`, framework 5.51.6.SR5, image
`DEV_MMX2_PAG_CN_G11_056PROD` (firmware export 2026-12-17). A later CN
firmware that runs the US MU1476 CarPlay stack, so the profile is the US one
with this firmware's own files (`regions/mu1502.conf`, label CN).

| File | P1502 vs MU1476 | Port |
| --- | --- | --- |
| libairplay, libnvss_video, libnvmedia_audio, mm-ipod, ipod-drvr-iap2, libiap2client, lsd.sh, 4 PF profiles | identical | US values |
| smartphone_integrator `8578e388` | build information only (date, host, changelist) | US SIHX patch moved over (`164ec0a1`), 64-byte margin checked |
| dio_manager `68d4ba47` | build information only | wired `4dd0d83b` from `tools/prepare_pcm4_loader.py`; US touch call site |
| btstack `09fe354b` | ~2000 4-byte address shifts | graft `2d7ae8f1`: every SDK, PLT, hook and `bt` address equals MU1476, grafted code byte-identical; patcher needs P1502 in its 0x5dc `rf_owned` case |
| libutil `bfd77cf1` | 4 bytes of ELF header | identity row only |
| lsd.jxe `85a37695` | 31089 classes (US 30941) | every class the wired and wireless add-ons patch, hook or link is identical; re-pin finds the US hashes, link probes pass; the US jars are used |
| iap2.cfg `520081a6` | 4 values | overlaid at run time from the car's own copy; align test runs on it |

The base card comes from `wireless-us/history/derive_p1502_base.py` (US 12-15 base card
in, `6252d57d` out, reproducible). It refuses unless every input hash and the
build-information-only difference hold, and it rewrites every installer,
manifest and registry line that names dio_manager.

On the universal card, P1502 is told from MU1476 by factory btstack and SI,
stock dio_manager, libutil and lsd.jxe; `test_universal_card.py` puts each of
those P1502 files on a US unit (and the reverse) and requires a refusal.
Not yet run on a P1502 car.

## ER K5126_1 / MU1394 (r6f)

Train `MHI2_ER_POG11_K5126_1`, framework 5.51.6 SR1 (2018-07-09), the same
firmware the EU wired v0.4.x cards target. Source: the MU1394 AIO image
(app50 and mifs50; app70 and mifs70 equal). `regions/mu1394.conf`,
menu label EU. ER is the MU1476 CarPlay code relinked at other addresses, so
every US recipe applies, but most binaries have their own hashes.

| File | ER vs MU1476 | Port |
| --- | --- | --- |
| mm-ipod, ipod-drvr-iap2, libiap2client, lsd.sh | identical | US values |
| libnvmedia_audio `b5b51ab1` | build information only; the six `NvMediaAudioDecoder*` functions equal | `aac=auto` |
| libnvss_video `b57f3eb1` | relink | the EU wired renderer `d89c3477` (US renderer with this NvSS pin) |
| libairplay `816f1fa8` | US + 0x10 | the EU row already in `native/pcm4_airplay_hook.c`; `airplay210.profile` `a0520230` (all 23 fingerprints at US + 0x10); alt-bridge redirects are fp[6], fp[7], fp[9]; cluster zoom off |
| smartphone_integrator `c2dc3966` | same object layout, other addresses | SI patcher MU1394 mode (`b2666b00`, cave 0x1c9000, controller 0x1c7c30, handler kick 0x1808e0); `libsi_adapter.so` gains the MU1394 cave header (PCM4, not MU0815) |
| dio_manager `16ce48ea` | relink; every array the receiver bridge reads checked word for word | `dio_symbols.h` gains the ER table (vtable 0x1a6560); second-finger site 0x15a284 in `pinch.c`; wired `e9c9429b` = the EU v0.4.x card's |
| btstack `cabbefc9` | relink | graft `af01bb78` with the unmodified MU1476 patcher |
| PF profiles | relink of the same rules | `history/derive_er_base.py` reads them from the efs-system 50 image (checked against 70) and adds the shared ATTACH |
| lsd.jxe `3f565206` | 11 classes fewer | all 27 add-on targets identical; refcheck 0 problems for both wireless jars; the US jars are used |
| iap2.cfg `50becf48` | ER values | overlaid at run time; align test passes on it |

The base card comes from `wireless-us/history/derive_er_base.py` (US 12-15 base card
and the EU wired v0.4.2 card in, `8aae3987` out). It takes the EU wired
renderer and library, refuses unless every input hash holds, and puts every
EU v0.4.x build (dio_manager, renderer, library, add-on jars) in the known
variant registry, so a car on any shipped EU wired card is recognised.

The settings page that the wireless add-on draws has English, Chinese and (0.7.5) Japanese
text only. The EU wired v0.4.1+ page also has German, French, Italian and
Spanish, so an EU car shows that page in English.

On the universal card, `test_universal_card.py` puts each ER-only file
(libairplay, NvSS, NvMedia, btstack, SI, dio_manager, libutil, lsd.jxe,
pf.conf) on a US unit (and the reverse) and requires a refusal.
Not yet run on an ER car.

## MU0816 (0.7.5)

Profile `mu0816` (`regions/mu0816.conf`). Seen on train `MHI2_JP_POG11_P0816`
(rel/CLU8_ASIA CL 10608687, framework 5.49.12 SR3, HMI
`HMI_PAG_MIB2_H_JP_G11_C8_170801`), export from a JP-market car. Profiles are
named by MU only; the train and market are data. MU0816 is the MU0815 code
relinked, so the MU0815 recipe applies:

| File | MU0816 vs MU0815 | Port |
| --- | --- | --- |
| libairplay, NvSS, NvMedia, mm-ipod, ipod-drvr-iap2, libiap2client, lsd.sh, PF profiles | identical | MU0815 values; `airplay210.profile` `b605f3e3`; wired runtime `eb1f1e6a` |
| smartphone_integrator `15e1fc29` | MU0815 + 8 (same object layout and stopped-byte test) | SI patcher MU0816 mode (`6a121a72`, cave 0x1c7000, controller 0x1c6778, kick 0x17f968); `libsi_adapter.so` MU0816 header (counts as MU0815: state-18 release on) |
| dio_manager `10c4396e` | relink (CDIOManager vtable 0x1a49e0; manager, SI and location code at the MU0815 addresses, now-playing moved +0x126c) | `dio_symbols.h` MU0816 arrays and now-playing row; second-finger site equals MU0815 0x15b094; wired `a044eb2e` (`tools/prepare_pcm4_loader.py`) |
| btstack `6ef393f1` | MU0815 + 5 build-string runs | graft `0c1456cf` with the unmodified MU1476 patcher; firmware diff runs carried unchanged, 1.4 MB from any graft edit |
| libutil `4a994a9d` | MU0815 + 4 ELF header bytes | identity row only |
| lsd.jxe `eb730ac8` | all 745 classes the MU0815 add-ons touch identical | MU0815 jars; the wired `complete.sh` checks this jxe |
| iap2.cfg `6bdcfff3` | model line only | overlaid at run time |

Base card: `wireless-us/history/derive_relinked_base.py mu0816` (MU0815 base
`f6e0b77a` in, `72e68a81` out). The settings page text is English, Chinese and Japanese
(0.7.5: a `ja` column, chosen for PCM language ja). Not yet run on an MU0816 car.

## MU1101 (0.7.5)

Profile `mu1101` (`regions/mu1101.conf`). Seen on train `MHI2_CN_POG11_P1101`
(dev/main CL 43378449, framework 5.51.6 SR1, HMI
`HMI_PAG_MIB2_H_CN_G11_C10_183800`), export from a CN-market car. MU1101 is the
MU1394 code relinked, so the MU1394 recipe applies:

| File | MU1101 vs MU1394 | Port |
| --- | --- | --- |
| libairplay, NvSS, NvMedia, PF profiles, mm-ipod, ipod-drvr-iap2, libiap2client, lsd.sh | identical | MU1394 values; `airplay210.profile` `a0520230`; EU wired runtime `1d347b17` |
| smartphone_integrator `b33dd55b` | MU1394 + 8 | SI patcher MU1101 mode (`35876410`, cave 0x1c9000, controller 0x1c7c40, kick 0x1808e8); `libsi_adapter.so` MU1101 header (PCM4, no state-18 release) |
| dio_manager `17bde898` | same CDIOManager vtable as MU1394; only the now-playing code moved | `dio_symbols.h` MU1101 now-playing row (tried when the MU1394 row fails); wired `c0e5d47a` |
| btstack `5fd2c581` | MU1394 + build strings + two trace line-number immediates (0x19d20/0x19d28, 20 KB from the graft edits) | graft `115ca1b9` |
| libutil `41d40e1c`, lsd.jxe `c5171690` | differ; all classes the MU1476 add-ons touch identical to MU1394 | identity rows; US jars |
| iap2.cfg `6ab1b4af` | own values | overlaid at run time |

Base card: `derive_relinked_base.py mu1101` (MU1394 base `8aae3987` in,
`87c304b9` out). As on MU1394, `pinch.c` has no MU1394/MU1101 second-finger
site, so the hook reports one finger there although the conf says on
(unchanged from 0.7.4 on MU1394). Not yet run on an MU1101 car.

`test_universal_card.py` puts each of the five files that tell a child from its
parent (btstack, SI, dio_manager, libutil, lsd.jxe) on the parent unit (and the
reverse) and requires a refusal, for mu0816/MU0815 and mu1101/MU1394.

## MU0818 (0.7.14)

Profile `mu0818` (`regions/mu0818.conf`). Seen on train `MHI2_CN_POG11_P0818`
(rel/CLU8_ASIA CL 10673428, framework 5.49.12 SR3), export from a CN-market car.
MU0818 is the MU0815 code rebuilt, so the MU0815 recipe applies:

| File | MU0818 vs MU0815 | Port |
| --- | --- | --- |
| libairplay `193a4fd9`, libutil `a550e4a0`, Wi‑Fi files, HMI classes (31053 of 31053) | identical | MU0815 values and jars; `airplay210.profile` `b605f3e3` |
| mm-ipod, ipod-drvr-iap2, libiap2client, lsd.sh, factory PF profiles | the MU0816 files | MU0816 values |
| NvSS `19d69f39`, NvMedia, NvMedia audio, libKD | build strings only | identity rows |
| smartphone_integrator `9d4f4be3` | MU0815 functions reordered in the low text; same stopped-byte test; FEC code stock | SI patcher MU0818 mode (`f85d60d2`, cave 0x1c7000, controller 0x1c6768, kick 0x17f960); `libsi_adapter.so` MU0818 header (counts as MU0815: state-18 release on; adapter `702c9fd0`) |
| dio_manager `12acacae` | rebuilt (CDIOManager vtable 0x1a4558, manager 0x568 bytes) | `dio_symbols.h` MU0818 arrays and now-playing row; `pinch.c` MU0818 second-finger site; wired `f1b9e142` (`tools/prepare_pcm4_loader.py`) |
| btstack `dcfaff68` | own build | graft `76a0a1bb` with the unmodified MU1476 patcher |
| lsd.jxe `4d1a6461` | differs; every class the MU0815 add-ons touch identical | identity row; MU0815 jars |
| iap2.cfg `fcd20ad8` | model string | overlaid at run time |

Base card: `wireless-us/history/derive_relinked_base.py mu0818` (MU0815 base
`f6e0b77a` in, `f609a9da` out). Wired runtime `c2a63f7f`. Patches against the
0.7.13 trees: `wireless-us/v0714-hook-mu0818.patch`,
`v0714-si-adapter-mu0818.patch`, `v0714-si-patcher-mu0818.patch`. The
`test_universal_card.py` swaps each telling file between mu0818 and MU0815
(btstack, SI, dio_manager, lsd.jxe, NvSS) and between mu0818 and mu0816 (the
same four plus libutil) and requires a refusal. Not yet run on an MU0818 car.

## MU1022 (0.7.20)

Profile `mu1022` (`regions/mu1022.conf`). Seen on train `MHI2_CN_POG11_P1022`
(dev/main CL 10768969, framework 5.51.6 SR1, HMI
`HMI_PAG_MIB2_H_CN_G11_C10_181200`), export from a CN-market car (GitHub issue
15; export tool v0.4.2, 4624 files). MU1022 is the MU1101 code relinked, so the
MU1101 recipe applies:

| File | MU1022 vs MU1101 | Port |
| --- | --- | --- |
| libairplay, NvSS, NvMedia audio, PF profiles, mm-ipod, ipod-drvr-iap2, libiap2client, lsd.sh, Wi‑Fi driver and firmware, mdnsd, uaputl | identical | MU1101 values |
| smartphone_integrator `06a118d9` | same size; one function rebuilt in place (0x365bc), branch words, build strings; every patched address and every address `libsi_adapter.so` reads unchanged | SI patcher MU1101 mode (`32eb7d36`; cave 0x1c9000, controller 0x1c7c40, kick 0x1808e8; equals the MU1101 image with the MU1022 stock bytes); adapter unchanged (MU1101 header) |
| dio_manager `5b2814bc` | relinked: MU1394 CDIOManager vtable 0x1a6560; manager, property, SI and location code at the MU1476 addresses (MU1101 - 0x18) with MU1101 words; now-playing at MU1101 - 8 | `dio_symbols.h` MU1022 arrays and now-playing row (tried when the MU1394 init fails and the MU1022 init matches); wired `e34a3d21` (`tools/prepare_pcm4_loader.py`) |
| btstack `024eb328` | MU1101 + build strings + the two trace immediates at 0x19d20/0x19d28 | graft `07b569e2` (unmodified MU1476 patcher) |
| libutil `16bf046a` (2 bytes), lsd.jxe `8d652367` | differ | identity rows |
| HMI: 852 of the 856 classes the US add-on overrides or links against | identical; `CarScreenFactory` (trip page data field 4 conditions), `CarScreenFactory$44`, `CarScreenBag3`, `PartialPopupManager` differ | US jar with `CarScreenFactory` rebuilt from the MU1022 stock class (`a962db88`) by `wireless-us/hmi/base/PatchFactoryFor.java` (PatchPage's seam; on the MU1476 class it reproduces the shipped `7327e3dc`): jar `9b810b98`, 86 other entries the US jar's bytes |
| iap2.cfg `5bfd58bf` | model string | overlaid at run time |

Base card: `derive_relinked_base.py mu1022` (MU1101 base `87c304b9` in,
`b0ad74f3` out). `card_parts.replace_callback` lets `CarScreenFactory` differ
from the base add-on only as a Java 1.4 page build (`PCM4AC_PAGE_PATCH` and the
`Pcm4acPage` call). Second finger: the dio fill call site is at the MU1476
address 0x15a26c but with branch word `ebfee488`, so `pinch.c` keeps one finger,
as on MU1101. `test_universal_card.py` swaps each telling file (btstack, SI,
dio_manager, libutil, lsd.jxe) between mu1022 and mu1101 and requires a
refusal. The car has no navigation module (no cluster map); wired CarPlay was
retrofitted. Not yet run on an MU1022 car.

## MU1302 (0.8.0)

Profile `mu1302` (`regions/mu1302.conf`). Seen on train `MHI2_CN_POG11_P1302`
(CL 43788296, framework 5.51.6 SR1, image `DEV_MMX2_PAG_CN_G11_053PROD`),
export from a CN-market car. MU1302 is the MU1101 code relinked again:

| File | MU1302 vs MU1101 | Port |
| --- | --- | --- |
| libairplay, NvSS, NvMedia audio, mm-ipod, ipod-drvr-iap2, libiap2client, lsd.sh, Wi‑Fi driver and firmware, io-pkt, mdnsd, uaputl, libc, libsocket | identical | MU1101 values |
| smartphone_integrator `d0e0e923` (car), stock `b829f359` (the car's file with the FEC word at 0x48104 restored; predicted) | relinked: every MU1101 signature, call site and the USB re-arm site at MU1101 + 8; `handler_event` moved to 0x1292f8 (same bytes); `record_ctor` (0x16aea0) and the re-arm tail differ only in branch displacements | SI patcher MU1302 mode (`f68cb504`; cave 0x1c9000, controller 0x1c7c48, kick 0x1808f0); the cave header is MU1101's with code + 8, ev_ctors/handler_event + 0x2600, low-text job functions - 0x2b40. Adapter: MU1302 header (`ac874c27`; PCM4, no state-18 release) |
| dio_manager `b8d5468a` | relinked: own CDIOManager vtable 0x1a65b0; manager, property, SI, geometry and location-vector code at the MU1101 addresses; location dispatch + 0x2184, now-playing + 0x3e80, listener + 0x3e84, layouts + 0x1904. Every changed word is a branch to the same function (whole-body compare, branches masked: 0 mismatches) or the same import | `dio_symbols.h` MU1302 arrays and now-playing row (chosen on vtable 0x1a65b0; iface prop 0x198b74); hook `90d810f1`; wired `59da88b3` (`tools/prepare_pcm4_loader.py`) |
| btstack `d358aeca` | MU1101 + build strings + the trace immediates at 0x19d20 | graft `29778652` (unmodified MU1476 patcher and the CN callback blob, which gives the shipped MU1101 and MU1022 grafts) |
| libutil `d8d638f8`, lsd.jxe `6814e4f3` | differ | identity rows |
| iap2.cfg `ea31db9d` | model string (`053PROD`) | overlaid at run time |
| HMI | the 30 classes the US add-on replaces equal MU1101 and US; of the 987 stock classes it links against, `CarScreenBag2`–`5` and `CarScreenFactory$209` differ from MU1101, and all 73 members the add-on uses in them are present | US jar unchanged (`37a546bf`) |

Base card: `derive_relinked_base.py mu1302` (MU1101 base `87c304b9` in,
`6ded1313` out; its SI row names the stock file). Second finger: no MU1302 site
in `pinch.c`, so one finger, as on MU1101 and MU1022. `test_universal_card.py`
swaps each telling file between mu1302 and mu1101 and between mu1302 and
mu1022 and requires a refusal. An older MU1302 export SI (`f2a908f1`) is not
known: it is refused. Not yet run on an MU1302 car.

## Third-party FEC-patched SI (0.8.0-rc4)

The common CN "CarPlay activation" sold online changes one word of
`smartphone_integrator`: in `CFecManager::notifyKey`, right after the prologue
`f0402de9 c00080e2 0cd04de2 54509fe5 0160a0e1`, `0270a0e1` (mov r7, r2)
becomes `0120a0e3` (mov r2, #1), so every feature code reads as granted. Offsets:
MU0815/MU0818 0x47224, MU0816 0x4722c, MU1101/MU1022 0x480fc, MU1302
0x48104, MU1394/MU1476/MU1502 0x480f4. Where we have both files the patch is that word
and nothing else: P1502 `8578e388` vs `d61153c7` (byte compare), and the word on
stock MU0818 `9d4f4be3` gives the reported car file `7c7e2afb` exactly.

The MU1101 (`b33dd55b`) and MU1022 (`06a118d9`) exports this project was built
from carry it, and so did their wireless SI images up to rc3 (`35876410`,
`41905ab0`; `32eb7d36`). From rc4 `factory_si_sha256` is the file with the word
restored (MU1101 `448b6376`, predicted; MU1022 `76242328`, matching a stock
car's reported prefix), the patched file is `factory_si_known_patched_sha256`,
and the wireless SI is rebuilt from the restored file (`605a0f1d`, `88eeff01`:
the old images with that word restored). MU0818 accepts `7c7e2afb` the same way,
and MU1302 (0.8.0) `d0e0e923` (stock `b829f359`, predicted).
The install (`manage.sh si_patch_note`) and the profile check
(`region-select.sh`) warn on the patched file: enable CarPlay with M.I.B. FEC
coding (00060800). The base cards still record the patched file; the packager
rewrites their SI row to stock plus alternate.

## Versions

**Every card from 0.6.16 on must carry (release rule):**
- `pcm4-log.txt` in the card's top folder (source `wireless-us/pcm4-log.txt`, added by `gem_shell` in `package_region.py`, `LOG_REQUEST`), so a boot with the install card left in SD1 writes `pcm4ac-kit/bootlogs/boot-NNNN/`;
- the two GEM Advanced items "WLAN coding - status" and "Enable WLAN coding" (`GEM_ADVANCED`, `wlan-coding.sh`);
- from 0.7.23, the GEM Advanced item "Reboot PCM (in 5 seconds)" (`reboot.sh`: the stock IOC restart M.I.B. uses, `on -f rcc /usr/apps/mib2_ioc_flash reboot`, refused while a CarPlay or wireless action or an M.I.B. job runs; `test_reboot.py`).
`package_region.py` enforces it: `gem_gate.gate_release_rule` refuses a regional card or a universal profile view that lacks `pcm4-log.txt`, either `esd/scripts/pcm4-wlan-coding-*.sh` wrapper, `pcm4-wireless/wlan-coding.sh`, `esd/scripts/pcm4-reboot.sh` or `pcm4-wireless/reboot.sh`. Do not remove that check.

**Names on the unit (from 0.7.0 on):** every file this project adds under its own folders starts with `pcm4ac-` (markers, scripts, firewall rules, the build tag `pcm4ac-build`; HMI classes `local/pcm4/Pcm4ac*`). The install writes `/mnt/app/root/pcm4ac-INSTALLED.txt` (version, profile, package and every file added or replaced, written by `carplay.sh write_note`, removed by Restore stock). Kept as they are: the folders `pcm4-wireless`, `pcm4-projection`, `pcm4-bootcard`, the `/tmp/pcm4-*` and other paths compiled into native binaries (renaming them needs a native rebuild), the EAP id `local.pcm4.vdata`, and the `/mnt/persist` names (`pcm4-cn-pf-originals`, `iap2-a19.rejected`, ...) so pairing and Restore keep working. Upgrade code reads an older install's `cn-*` files through `qnx-tools.sh installed_file`; `package_region.py drop_legacy_names` removes the base cards' old names and records their new names in `payload.sha256`. An upgrade runs the wired step first, then the wireless swap; the add-on's switch-file checks (`Pcm4acPairWindow`, `Pcm4acSmiProbe`, `Pcm4acBluetoothProbe`, `Pcm4acBootAudio` `enabled()`) also accept the older `cn-hmi-callback` / `cn-boot-audio-handback`, so either step stopping leaves a working pair and Install again finishes. `test_universal_select.py` checks what the universal card places for each profile. `test_upgrade_layout.py` checks a 0.6.17 install upgrades (plain, wired step failing, wireless step failing) and restores with the new card. Old packagers, patches and the first US runtime are in `wireless-us/history/` (not imported by current code). Install and upgrade also copy the stock recovery files to `<SD>/pcm4ac-kit/backups/carplay-<stamp>-<pid>/` (`carplay.sh sd_backup`, a warning only if it fails).

**Card folder and wired package (from 0.7.0 on):** the base cards' `pcm4-tests/`, `stage6` and `stage7` names are mapped at pack time by `wireless-us/wired_names.py`, the only place that knows them: `pcm4ac-kit/wired/` holds the wired installer, `pcm4ac-kit/wired/full/` its one package (the unused `stage6/full` copy without the settings page is dropped), GEM actions are `wired-*`, the receipts on the unit are `settings-enabled` / `page-enabled`, and the add-on classes `Pcm4acSettings`, `Pcm4acPage`, `Pcm4acFlush`, `Pcm4acStorageProbe`, `Pcm4acScreenProbe`. `gate_names` refuses a card with an old name; the one exception is `old_state` in `complete.sh`, which finds the receipts of an older card. The HMI build makes one jar per region (`hmi_addon_jar`). `stage6/` and `stage7/` in the repository stay: they are the sources of the wired v0.4.x releases.

**Release folder (from 0.6.17 on):** `private/releases/pcm4-wireless-v<version>/` keeps everything from the build (regional cards, components, hmi jars, pkg and test logs). Each version also gets a `release/` subfolder with only what is handed out: the universal card, `pcm4-log-card-sd.zip`, `pcm4-restore-card-sd.zip`, `RELEASE_NOTES.md`, `INSTALL.html` and its own `SHA256SUMS.txt` over those files. Rebuild it after every repack so it never holds an older card.

From 0.5.0 the wireless card uses MAJOR.MINOR.PATCH, on the same number line as
the public wired releases (v0.4.2). The version is `version=` in
`wireless-us/regions/shared.conf`. `package_region.py` refuses any other form
and writes it to `pcm4-wireless/region.conf` (so it is in every evidence
`region.txt`), the region README and the universal README. Release files are
`<card_name>-v<version>-sd.zip`; the universal card is
`pcm4-wireless-carplay-v<version>-universal-sd.zip`.

- PATCH: fixes with no new switch, region or behaviour change.
- MINOR: new features, new firmware profiles, changed behaviour.
- MAJOR: stays 0 until a release has been verified on cars.

| Version | Former name | Contents |
| --- | --- | --- |
| 0.7.18 | ON (every profile) | Navigation start wait. The stock HMI start queue (`ComponentState.enqueueWaitAfterFullStart`, domain 6) blocks on `WaitForStartupSyncer(syncNav)` for up to `StartupManager.TIMEOUT_MAP_AVAILABLE = Long.getLong("WAIT_FOR_MAP_AVAILABLE", 20000)`; on timeout it only logs and the queue goes on (phone, car DSIs, browser, then STARTUP FINISHED and the SI DSI), navigation keeps loading. The same in the CN (`3b38e5f5`) and US (`f85ce460`) stock jars. The v0.4.2 wired `lsd.sh` (all profiles) sets `-DWAIT_FOR_MAP_AVAILABLE=20000` once; `package_region.replace_wired_lsd` replaces that line (`STOCK_NAV_WAIT`) with `LSD_NAV_WAIT`: built-ins only, `/mnt/persist/pcm4-wireless/nav-wait.conf` `ms=3000|5000|10000` sets it once to that value, anything else 20000 (the option stays set exactly once). Installed lsd.sh `ebb6fb5a`; the 0.6.7-0.7.17 one (`a6609df0`) is added to the known variants. Settings page row 13 **Navigation start wait** (after Wireless start wait; popup 20 / 10 / 5 / 3 s, `navwait=N` with the switches, `Flags.CHOICES`), keeper `apply_navwait` writes `nav-wait.conf` (20 removes it), state line `navwait=N`. `Pcm4acSmiProbe` logs `nav-wait=` (the property the HMI received) in its load line. Jars: the shipped 0.7.17 jars with `Pcm4acPage*` and `Pcm4acSmiProbe` recompiled (same sources reproduce the shipped classes byte for byte): CN `8071254c`, US `707a6ea2`. Not yet car-tested; whether `/mnt/persist` is mounted when `lsd.sh` runs is read from the `nav-wait=` log line. |
| 0.7.19 | ON (every profile) | Cluster media page during wireless CarPlay. The stock `TerminalModeBapCombi$ActiveDeviceStateListener.updateActiveDeviceState` (identical in the CN and US stock jars, sha `1edeab43`) sends the cluster `ActiveInfoState 9`, `ActiveSource` 37/39/40, an empty station and position 65535 only when the current device is `ACTIVATING`; a wireless session reaches `ACTIVATING` before it is the current device and is announced only at `ACTIVE`, so the cluster never got source 37. `PatchActivating` (pins the listener sha and the method start `aload 1; connectionState; ACTIVATING; is; ifeq`) inserts `aload 1; invokestatic Pcm4acClusterSource.activation(TMDevice)Z; ifne <stock block>` before it. The helper returns true once per session for a CarPlay device that is `ACTIVE` and was never seen `ACTIVATING`; it resets when the device leaves `ACTIVE`; any Throwable returns false. `package_region.py` checks both classes or neither (`CLUSTER_SOURCE`) and treats the listener as hooked. `Pcm4acSmiProbe` logs `np activation …`. Jars: the shipped 0.7.18 jars + the two classes and the probe rebuilt (0.7.18 probe source reproduces the shipped class byte for byte): CN `a1f5b95d`, US `2c4b8514`. `Pcm4acClusterSourceTest` drives the patched stock listener (wireless, wired, Android Auto, second session) on both families. Daemon `a4eac0fb` (`wireless-us/v0719-daemon.patch`, diff of the 0.7.17 tree, home `pcm4-v0719`, same Dockerfile, which rebuilds `a8fb5e04`): when only the Wi-Fi settle wait holds the phone's offer, the daemon sends SI HELLO + UPSERT (no ACTIVATE) once per RFCOMM generation, so the HMI sees the phone and SI's 3.5 s discovery settle (`SI_HMI_SETTLE_MS`) runs during the wait; the later START keeps the record's first publish time and is admitted at once (US MU1476 0.7.18: START answered SI busy 3.5 s on every boot). Not yet car-tested. r3 (2026-12-27): Russian settings page (PR 14 + the two 0.7.18 rows, `t()` falls back to English for a missing column); the r2 jars (CN `a1f5b95d`, US `2c4b8514`) with only `Pcm4acPage$Text` replaced, after the r2 page rebuilt byte for byte; jars CN `bd614d34`, US `fa33728c`, r2 jars added to `hmi_known_addon_sha256`; universal `75101a93`; Pcm4acPageTest (ru) and Pcm4acSettingsClusterTest pass for both, gem_gate passes, each card differs from r2 only in the jar and the files that list it. |
| 0.7.20 | ON (MU1022; every other profile: the hook only) | MU1022 profile (see "MU1022 (0.7.20)"). Hook `c862f4a4` (home `pcm4-v0720-hook` = `pcm4-v0715-hook` plus the `dio_symbols.h` MU1022 rows; stamp `2026-12-27_v0720`; the unmodified tree rebuilds `fdb797df`; exported symbols identical): the seven other firmwares resolve exactly as before (`test_dio_symbols` PASS on MU1022, MU1101, MU1394, MU1476 plus the CN family). SI patcher: `PCM4_MU1022_SI_SHA256` takes the MU1101 tables. `derive_relinked_base.py mu1022`, `PatchFactoryFor.java`, `card_parts.PAGE_FACTORY`. Every other card differs from 0.7.19 only in the hook, the version and the files that list them; identity manifests of the seven older profiles unchanged. Tests 130/131 on home (`~/fable0720/runtests0720.sh`; the one failure is the known `ucard-asis`), including combined and bootcard on MU1022, the MU1022/MU1101 refusal swaps and 0.7.19 → 0.7.20 upgrades on the seven older profiles. Universal `32951fb0`. Not yet car-tested. |
| 0.8.0 (MU1302) | ON (MU1302; every other profile: the hook and the SI adapter only) | MU1302 profile (see "MU1302 (0.8.0)"). Hook `90d810f1` (the 0.8.0 tree, which rebuilds `0d4669dd`, plus the `dio_symbols.h` MU1302 rows; stamp `2026-12-30_v080`). SI adapter `ac874c27` (the rc2 tree, which rebuilds `b202bf8e`, plus the MU1302 header in `si_runtime_guard.c`). Both additions are chosen only on the MU1302 vtable or cave header. Not car-tested. |
| 0.8.6-rc1 | ON (every profile) | Navigation start wait removed (row above). Daemon `dab6ae3d`: the phone's Bluetooth link closes after 3 s of Wi-Fi streaming (was 15 s); redial and stall budgets still reset after 15 s. Hook `1120f103` (HOOK_AUDIO=0): Buffered music switch (type 103, 5.1 on BOSE/Burmester, 5.1.2 folded, off by default; phone label Dolby Atmos/Dolby Audio via DCXEnabled); Opus calls: any packet length, loss concealment + FEC instead of silence (holes over 200 ms stay silent), decoder reset after 3 errors in a row. 0.8.5 `lsd.sh` allowed as an older install. Jars rebuilt: US `9e3752ab`, CN `936eb130`, MU1022 `a1ed2a18`; the rc5 jars are in `hmi_known_addon_sha256`. Not car-tested. |
| 0.8.6 | ON (every profile) | Navigation start wait removed (no gain in the car: the map is ready long before the wait ends). The settings row and popup, the keeper's `navwait=` and the state line `navwait=` are gone; the keeper deletes a `nav-wait.conf` kept by 0.7.18-0.8.5. `replace_wired_lsd` no longer replaces the stock `-DWAIT_FOR_MAP_AVAILABLE=20000` line (only the start-up list folder, plus the card check); the 0.8.5 `lsd.sh` (`28bf0e44`) joins the known variants with `a6609df0` and `ebb6fb5a`. `card_parts` rejects a page jar that still has the row. `Pcm4acSmiProbe` no longer logs `nav-wait=`. |
| 0.8.5-rc6 | ON (every profile) | Music (102) resend and gap logging, from the MU0815 rc5 log (every control packet was rejected: `malformed=254`, `resp=0`). Hook `e7cd9c33` (rc5 tree plus `mainhigh_control.{c,h}`, `media.c`, `audio_queue.{c,h}`, `audio_stream.c`). Retransmit replies are accepted without the embedded `0x80` check (the tag decides); PT 215 anchors counted, not rejected; rejected packets' first 16 bytes logged; each gap's start and length logged. Daemon, SI, jars unchanged from rc5. |
| 0.8.5-rc6 | ON (every profile) | Music (102) resend and gap logging, from the MU0815 rc5 log (every control packet was rejected: `malformed=254`, `resp=0`). Hook `e7cd9c33` (rc5 tree plus `mainhigh_control.{c,h}`, `media.c`, `audio_queue.{c,h}`, `audio_stream.c`). Retransmit replies are accepted without the embedded `0x80` check (the tag decides); PT 215 anchors counted, not rejected; rejected packets' first 16 bytes logged; each gap's start and length logged. MU0815/MU0816/MU0818: stock `connectionmanager` replaced at install by a 20 MHz copy (`connman_20mhz_patcher.py`; stock 040b5370/5995c1bb/1a0d8fcf, patched 02ff5648/ffe4f8a8/ac18c2df; `$state/connman-20mhz.disabled` keeps stock). `manage.sh` shares one apply/restore path for uaputl and connectionmanager. Daemon, SI, jars unchanged from rc5. |
| 0.8.5-rc5 | ON (every profile) | Fixes from the MU1101 rc4 log. (1) `Pcm4acBootAudio` E: the start-up filter (`StartupManager$StartupFilter`) also discarded the model update of rc4's early `enqueueLastmodeChange(-1, 40)`, so the record said Home while the screen stayed black. It passes only key presses of apps that have a start-up `key_code` (Navi 5, Map 82, Phone 4, Tuner 1, Media 2, Car 7, Tone 35 in every profile's `hmi_startup.json`); Home has none, so a Home key press cannot pass either. E now waits for `/tmp/startupFinishedFlag` (at most 180 s) and queues Home only if no CarPlay session is live and the screen app is still 43. (2) `Pcm4acWirelessFix.autoDeactivate`: a wireless entry whose SI session went live and has ended is deactivated as stock does (kept while being admitted, live or holding CONNECTED). Kept active, it held the HMI's active-phone slot: a cable plugged in during wireless CarPlay (rc4 boot 3, 71.7 s) started wired CarPlay in SI with Home and no CarPlay icon on the screen. Jars us `9b7e898b`, cn `5a1c5599`, mu1022 `9f683ea0`; rc4 jars known. (3) Hook `ea7cc8ac`: the audio line's `dec_max_us` is the period's slowest decode; music adds `retx_req/retx_retry/retx_ok/retx_futile`; `MainHigh control stats` at WARN. (4) Boot card snapshots at 1 and 3 min, every 5 min to 30 min, every 10 min to 2 h. Not car-tested. |
| 0.8.5-rc4 | ON (every profile) | Two blank-screen fixes from the MU1101 rc3 log, logging, and the legacy restore card. (1) `Pcm4acBootAudio` E: when the last CarPlay session (wired or wireless) ends before `/tmp/startupFinishedFlag` and `LastmodeHandler.getLastmode(-1)` is 43, a daemon thread calls `enqueueLastmodeChange(-1, 40)` (what `StartupManager.requestAppStart` does); the stock `StartupFilter` drops the state machine's own Home event until start-up finishes (MU1101 boot 3: cable out at 38.6 s, Home only at 59.0 s). Log line `E: ... -> Home|stock`. Jars: the rc3 jars with only `Pcm4acBootAudio*` rebuilt (the rc3 source rebuilds the shipped classes byte for byte first): us `2abf331e`, cn `663fcd42`, mu1022 `0920012c`; rc3 jars added to `hmi_known_addon_sha256`. (2) Daemon `1b883a2e` (`iap_tunnel.rs`, `lib.rs`; 269 host tests; rc2 tree rebuilds `87293281`): on the Paused(Hotspot) transition a Wi-Fi session is ended at once (`TunnelServer::close`, then receiver reset) instead of living on until the phone's socket times out (MU1101 boot 4 03:40: HMI asked for CarPlay at 03:45.7, old session closed only at 03:52.0). (3) Hook `3b353d5d` (stamp `2027-01-01_v085rc4`; the 0.8.0 tree rebuilds `90d810f1` first): WARN lines `110 screen <ms>: fps= min= max= ... gap_max_ms feed_avg_us feed_max_us` every 30 s and `110 screen end`; audio `compressed stream` at start, `stream end` with totals and decode stats, and an `audio <ms>` line every 30 s only when gaps, late packets, empty queue, re-anchors, resets, decode errors or a decode of 20 ms or more happened. No cluster frame-rate change (`ALTSCREEN_WIRELESS_MAX_FPS` stays unset). (4) `package_region.py --region all --legacy-restore OUT`: `pcm4-legacy-restore-card-sd.zip`, the universal card with `regions/legacy-restore-known.json` (the pre-0.7.7 jar, library and renderer hashes of the 0.8.5-rc1 confs) added back and no `floor_registry`; GEM has Restore stock, status, logs, firewall restore, SD check, reboot and profile check only; the install wrappers are not on the card. `test_upgrade_patch.py --legacy VIEW` restores a 0.7.6 install to exact stock with it. Not yet car-tested. |
| 0.8.5-rc3 | ON (every profile) | rc2 without its carplay.sh version check (it exited silently on the unit's shell). Instead the wired installer knows only builds from 0.7.7 on: `floor_registry` rebuilds `known-variants.manifest` from this card's own wired files and stock originals, the 0.7.7+ add-on jars (`hmi_known_addon_sha256` pruned, about 35 to 58 entries per profile dropped), and the 0.7.7-0.7.17 and 0.7.18-0.8.4 `lsd.sh`. `wired_lib_known_sha256` and `wired_runtime_known_sha256` are empty (0.7.7 on ships the same library and renderer). An older install stops at the wired step with its wired files unchanged; its own card or the restore card restores it. Daemon and jars as rc2. |
| 0.8.5-rc2 | ON (every profile) | Wireless start wait default 1 s (was 15 s; the keeper removes `wifi-settle.conf` for 1 s, writes `seconds=N` for 5/10/15). iAP2 zero-ACK send window (PR 41) with a shared `zero_ack()` helper. Daemon `87293281` (`wifi_settle.rs`, `vendor/iap2-link`; 268 host tests). Add-on jars: only `Pcm4acPage$Flags` and `$Text` rebuilt (us `b60f555b`, cn `1075bd5a`, mu1022 `a3f2babb`; the rc1 jars are known upgrades). `carplay.sh` refuses Install and Alt-only over a build before 0.7.7 (or one with no version) and changes nothing; Restore stock still knows every older build's files (the known-variant lists stay, since restore checks them too). |
| 0.8.5-rc1 | ON (every profile) | CarPlay before navigation (settings switch `early`, off by default). Keeper flag `/mnt/persist/pcm4-wireless/startup-before-navi.enabled`. The wired `lsd.sh` replaces the stock `-Dipl.config.dir.hmi_startup=$BASE_DIR/lsd` line: with the flag, `/mnt/app/root/pcm4-wireless/startup/hmi_startup.json` readable, no `development_activated`, no `lsd/hmi_startup.json` and `/ifs/lsd.jxe` of the size in `startup/lsd.jxe.size`, the HMI reads that folder; otherwise the stock folder (an absent or broken file there falls back to the copy in `lsd.jxe`). `/tmp/pcm4-startup-order` says which. The 0.7.18-0.8.4 `lsd.sh` (`ebb6fb5a`) is a known variant. New region keys: `hmi_startup_stock` (+`_sha256`, the stock `resources/hmi_startup.json` of the profile's `lsd.jxe`, kept under `private/`) and `identity_lsd_jxe_size`. `startup_order.py` moves only the `TerminalMode` item of `LastmodeOrder` to right after `Search` (byte-exact; checks Search is right before Navi, the size, and that the parsed JSON is equal apart from that order); 6 distinct stock lists across the 9 profiles. `PatchNavi` (stock `NaviAppHandler` `ee33adf8`, `NaviAppHandler$1` `0b0d52fa`, identical on all 9; `StateHandlerImpl` `608c9d90` CN family, `94684a10` others) calls `Pcm4acNaviGuard`: with the flag, when built-in route guidance is active (`updateRgActive(true)` or the navigation service arriving with it on) while the CarPlay device owns navigation, the stock `stopRouteGuidance()` runs (at most 3 per boot; log `/tmp/pcm4-navi-guard.log`). `Pcm4acSmiProbe` writes `/tmp/pcm4-carplay-app-started` at the first `NotDiscovered.enter`; daemon `d997302a` (`lib.rs`) opens its cold-boot gate on that flag or `startupFinishedFlag` (35 s fallback kept; the 0.8.4 tree rebuilds `dbed2ec8`). Jars on the 0.8.4 jars (page and probe from the 0.8.4 source rebuild byte for byte): CN `cfb0475f`, US `8a5dc551`, MU1022 `397267e7`; 0.8.4 jars added to `hmi_known_addon_sha256`. Not yet car-tested. |
| 0.8.4-rc2 | ON (every profile) | One start request per attempt. Daemon `7e915b46` (`carplay_control.rs`, `lib.rs`; 268 host tests): with a Bluetooth link the phone is asked to start only by StartSession over iAP2. The Wi-Fi CarPlay Control connect (`GET /ctrl-int/1/connect`), which first reached a phone with rc1's own mDNS responder, is sent only with no Bluetooth link. `StartClaim` (one atomic word: generation and owner) is checked by the Wi-Fi worker right before it writes; the AwaitingMedia retry resends 0x4301 only. MU0815 rc1 field log: both requests reached the phone 70 ms apart after a cable unplug, and it never connected to the receiver. Everything else as 0.8.4-rc1. |
| 0.8.4 | ON (every profile) | MU1302 base card `6170357c` (`wireless-us/history/fix_mu1302_pf.py`): saved-pf/stock and saved-pf/modified are the MU1502 set. MU1302 ships the MU1476/MU1502 firewall files, in the 0.8.0 export too; 0.8.0 to 0.8.4-rc2 expected MU1101's and refused every MU1302 unit on the four pf rows. `test_stock_firewall.py` pins each profile's stock set (the identity rows are built from the card's own files, so no other test could see it). Wi‑Fi back to stock: daemon `dbed2ec8` (`wifi_ie.rs`; 267 host tests) no longer sets the video aggregation table or `addbapara 65535 32 32` (upstream 5e124e9, never measured); only TX power stays. Alt Screen frame counter: cable about 29 fps, Wi‑Fi with the stock table 29.5 (3 sessions), with ours median about 19 (24 sessions). The table is now the settings-page switch Wi-Fi video bundling (`aggr`, off): page → `/tmp/pcm4-flags-request` → keeper → `/mnt/persist/pcm4-wireless/wifi-video-aggr.enabled` → `pcm4ac-start-ap.sh` at the next hotspot start (stock table otherwise, and on refusal). Jars: only Pcm4acPage* rebuilt on the 0.8.0 jars (CN `b15401a1`, US `2d2e46eb`, MU1022 `e1dd613c`; the 0.8.0 jars stay known). Everything else as 0.8.4-rc2. Also: `wireless_runtime` `476f3403` and `mdns_probe` `7ece4d46` from `gpl-source/hook/wireless/integration` (shared components; the unchanged sources rebuild the base-card `47f5d3d7` / `951588d1` first): a slow start-up probe is no longer fatal (MU1101 rc2 boot 2), a dead responder's socket and pid file are removed, a hung one this runtime started is replaced, two failed health probes restart the responder with the bootstrap kept; `runtime.sh` adds 20 slow retries 30 s apart. QEMU: `wireless-us/qemu-mdns/run.sh` (12 cases). |
| 0.8.4-rc1 | ON (every profile) | Wireless survives a wired session. Own wireless mDNS responder `pcm4ac-mdnsd` `7de401c1` (`gpl-source/patchers/mdnsd_wireless_patcher.py` on the stock mdnsd `843581c8`, the same file on every profile): socket and pid file in `/var/run/mdnsw`, every interface except `uap0` rejected. Stock wired dio starts and stops the stock mdnsd in `/var/run/mdnsd` (MU1101 0.8.2: its exit deleted the shared socket and pid file, the runtime ended), and SI's `carplay_cleanup.sh` slays processes named `mdnsd` (slay compares the whole basename). `runtime.sh` makes `/var/run/mdnsw` (0755) and exports `CP_MDNS_BINARY`, `CP_MDNS_RUN_DIR` and `DNSSD_UDS_PATH` (runtime probe and daemon); `carplay-child.sh` exports `DNSSD_UDS_PATH` for the wireless receiver only (libairplay uses the stock `libdns_sd.so.1`). The 0.8.2 wired mdns guard is no longer shipped. The 0.8.3 cleanup overlay is removed; the 0.8.3 daemon and restart loop are kept. Not yet car-tested. |
| 0.8.3 | ON (every profile) | Wireless survives a daemon death and a wired session's cleanup. Daemon `b92ad386` (`main.rs`): SIGPIPE ignored; TERM/HUP/INT logged with the sender's pid and program, then the same signal. `runtime.sh`: an unexpected runtime end (not 0, 75, 78, and not while stopping) starts the runtime again after 3 s, at most 3 times in a row; 10 minutes up resets the count (`test_runtime_restart.py`). `pcm4ac-carplay-cleanup.sh`: one-boot `ln -sP` over `/etc/scripts/carplay_cleanup.sh` (SI's `cleanupScript`, same file on every image, ends with `slay ... mdnsd`), laid by `runtime.sh` only over a script with that stock slay line; while the runtime in `/tmp/carplay_mdns_managed` is alive the stock script is skipped (`[cleanup]` in `/tmp/carplay_wrapper.log`), otherwise its RAM copy runs. Kill switch `cleanup-overlay.disabled` (`test_carplay_cleanup.py`, real stock script, five shells). Not yet car-tested. |
| 0.8.2 | ON (every profile) | Unplug dials the USB phone. Wired add-on `713a1746` and launcher `625bb4e2` (see "Wired add-on: turn-by-turn (r5) and the USB phone address (0.8.2)"): profile by size, group 0x4E patched with 0x4E0E, `usb-phone` record, always preloaded, two-step rejection (`iap2-rgd.rejected`, `iap2-usbid.rejected`); `rgd.on` is gone and the HMI switch applies live. Daemon `cc99f949` (`usb_phone.rs` new, `lib.rs`): at a wired release the recorded phone is dialled first with a pair tag unless declined, refused, unavailable, deleted, denied or auto-connect is off; a wired release that lands mid-pass waits for the next pass. 264 daemon host tests; add-on tests on all nine driver images under ASan/UBSan and TSan; the driver's table users (receive, send, listing, log, disable) checked statically for the 15-entry group. Not yet car-tested. Wired mDNS guard `libpcm4-mdns-guard.so` (`0600f8bb`, `wireless-us/mdns-guard/`): preloaded only into the stock wired dio_manager by `carplay-child.sh`; its `kill()` skips TERM/KILL of the mdnsd whose parent is the live runtime in `/tmp/carplay_mdns_managed` (stock dio stopped it at every wired start and end), logged as `[mdns-guard]` in `/tmp/carplay_wrapper.log`. Bluetooth graft `f5668610` (blob `e57da02f` plus the `tx_busy` fix, `gpl-source/hook/wireless/graft/`) on all nine stock btstacks with the unchanged patchers: daemon frames are read while a send is in flight, and a send not completed in 5 s closes its link (`[cp-graft] send not completed in 5s`). |
| 0.7.17 (HMI part, repack) | ON (MU0815, MU0816, MU0818) | Cluster skip into CarPlay. The CN-family stock HMI (`TerminalModeBapCombi` `bb21062e`, the same bytes on all three) registers no `CombiBAPServiceTerminalModeListener`, so the cluster audio module's skip never reaches the phone; MU1101 and later register `TerminalModeBAPCombiListener` from `TerminalModeBapCombi.init()`. `wireless-us/hmi/PatchSkip.java` adds one static call before `init()` returns, `Pcm4acCarplaySkip.register(context, this)`; the listener calls `IPlayerModificationListener.skip(count > 0, |count|)` and answers the cluster through the connector's `skipResult` (looked up by reflection, guarded), as the later firmware does. Logged as `np skip ...`. CN jar `3fd8f1dd` (the 0.7.16 jar `a21983b4` + PatchSkip + rebuilt Pcm4acSmiProbe; `Pcm4acCarplaySkipTest`); US jar unchanged. `package_region.py` accepts the two classes only together (CARPLAY_SKIP); `card_parts.HELPERS` gains the listener. |
| cluster skip tracker (branch `fix-cn-cluster-skip`, planned 0.7.21) | ON (MU0815, MU0816, MU0818) | The 0.7.17 skip never reached the cluster: the CN-family `ServiceManagerAudio.trackServices()` (`18ccd7f3`) opens its ServiceTracker on Tuner, Media, TV and Tone listeners, `SwDiagnosisManager` and `ExternalKeyListener`, without `CombiBAPServiceTerminalModeListener` (MU1476 lists it fifth; `addingService` and `BAPIndicationHandlerAudio` already handle it on both). MU0815 car log: `np skip registered`, no `np skip count=`. `wireless-us/hmi/PatchSkipTrack.java` inserts `Pcm4acCarplaySkip.track(String[])` before the list is stored (`astore_1`); `track` appends the listener name, logs `np skip tracker n=6->7`, returns the stock list on any error. CN jar `68790d59` (shipped 0.7.19 r3 `bd614d34` + `ServiceManagerAudio` + rebuilt `Pcm4acCarplaySkip`; the old class rebuilds byte for byte first); `Pcm4acSkipTrackTest` runs the patched stock `trackServices()` and checks the tracker's seven names; `Pcm4acCarplaySkipTest` still passes. `package_region.py` accepts `ServiceManagerAudio` only with the PatchSkip pair (SKIP_TRACK). Not car-tested. |
| cluster turn-by-turn function sync (branch `fix-cluster-tbt-route-end`, planned 0.7.21) | ON (all) | Turn-by-turn blank after stopping and restarting a CarPlay route (MU1101 report). Stock `AppConnectorNavi` opens a BAP function sync on every RGStatus change (17, 39, 23, 18, 49) and ManeuverDescriptor change (23, 18, 49; not for main element 6, 9, 10) and closes it when each function is written or after 20 s; the stock `CombiBAPListener` always writes RGStatus+ActiveRGType and ManeuverDescriptor+DistanceToNextManeuver+ExitView together. Ours wrote neither ActiveRGType nor ExitView and skipped unchanged distances. `TbtGate` keeps the last stock ActiveRGType/ExitView, `ClusterTbt.write` repeats them in the stock order, `clearRoute` is the stock route-end set. Jars CN `54de8d7c`, US `9f124b39`, MU1022 `781d2bf8` (old classes rebuild byte for byte; only `ClusterTbt*`, `TbtGate` change). `ClusterTbtTest`: start, maneuver-change and route-end order. Hook (same branch): a route state 0 no longer clears stored maneuvers until it proves to be a real end (MU1101 log: restarted routes had a maneuver list with no maneuver data for 9 min; iOS sends each maneuver once). Second MU1101 log: the real cause is iOS renaming the navigation source between LOADING and PROCEED_TO_ROUTE; the hook took it for a provider switch and dropped the maneuvers. A rename while a route runs now keeps them. Hooks `8008ad64` (0.7.15 tree, `gpl-source`) and `4a2f84e0` (0.7.20 tree); tests `restarted_route` and `source_rename` fail on the old code. Not car-tested. |
| 0.7.17 | ON (every profile) | Faster wireless start. Daemon `a8fb5e04` (`wireless-us/v0717-daemon.patch`, diff of the 0.7.10 tree, home `pcm4-v0717`): the stall watchdog stands aside once the phone sent 0x4300 with wireless available (`ControlMachine::carplay_offered`, `View.offered`); the car owns the start from there (settle wait, SI busy retries, then the recovery media watchdog). US MU1476 0.7.15 boot 7 lost 4 s to a redial after a START answered SI busy was read as "no 0x4300". A START answered SI busy before 0x4301 is bound is retried every 0.5 s (was 2 s), up to 20 times (same 10 s budget); the SI adapter's 3.5 s HMI settle is unchanged. Every other component as 0.7.16. Not yet car-tested. |
| 0.7.16 | ON (every profile) | Charge-only cable during wireless CarPlay. Stock SI answers a USB iPhone that may not start CarPlay (CarPlay blocked for it, a failed CarPlay test, a deactivated or iAP1-launched device on re-enumeration, a disconnect job for a present device that is not the active one) with the iAP1 launch flag (`/tmp/smFlagLaunch_iAP1_otg`, `_<device>_<port>` or `_force`) and a USB port reset, so the iPod driver takes the phone; a running wireless session went down with it. **Gate A:** every SI image gets a sixth hook, at the entry of the iAP1 launch trigger (MU1476/MU1502/MU1394 0x17ecf8, MU1101 0x17ed00, MU0815/MU0818 0x17dd7c, MU0816 0x17dd84; the same 44 entry bytes and three callers on all seven, checked by the patcher), adapter slot +32, consumed result 0 = the stock "flags already exist" return (no request flag, no reset job, no pending deactivation). Its trampoline (cave +0x290, 92 bytes) also reads the adapter table size, because the word behind the 0.7.14 adapter's 32-byte table is a live pointer: an adapter without the slot gets the stock code. The adapter answers 1 only while a wireless session owns SI (active phone with a session, present, not being removed, no wired hand-over pending: the `si_control_child` test) or when the device is itself a wireless phone record. **Gate B:** a `creat64` interposer in the adapter (SI's only `creat64` caller is its flag writer) returns a `/dev/null` descriptor instead of creating a launch flag in that state; the `_request` flag and every other file pass. It is active only when the SI image carries the Gate A hook (`si_guard_iap1_hook`, read from the cave), because without Gate A a missing flag makes SI reset the port again after each re-enumeration; `package_region.py` refuses an SI image without the hook and an adapter without the log line. Log (si.log, counts only, written from the adapter tick): `si iap1: held=<n> file_held=<m> wireless=<0|1>`. SI images (`region_si`, replacing the base card's `base_si_sha256`): mu0815 `7ab0130e`, mu0816 `e6b03f4c`, mu0818 `ad1bdb1c`, mu1101 `41905ab0`, mu1394 `a63c9cfb`, mu1476 `20cc2f53`, mu1502 `e5f4c88b` (`wireless-us/derive_mu1502_si.py`: the MU1476 patch moved onto the MU1502 stock file, as for its first base card; the same route gives the 0.7.15 image `164ec0a1`). Each differs from its 0.7.15 image only in the 12 entry bytes and the new trampoline. Adapter `96fafb1f` (`wireless-us/v0716-si-adapter-iap1.patch`, `v0716-si-patcher-iap1.patch`; source `gpl-source/si-adapter`, `gpl-source/patchers`). Host tests: controller cases (held while live; stock for wired hand-over, removal, idle, the request flag), guard layout (hook detection, six stock images through the patcher), image gate on the seven images, and the trampoline run in Unicorn on the seven images (`test_si_iap1_trampoline.py`: no adapter, short table, empty slot, answer 0, answer 1). Not run on a car: which stock path fires on plug-in, and what the HMI shows for the phone left in host mode. After the wireless session ends the phone stays enumerated without an iPod source until it is replugged or connected from the PCM. |
| 0.7.16 (HMI part) | ON (every profile) | Cluster song log. The shipped 0.7.15 jars plus `wireless-us/hmi/PatchNp.java`: five logging entry hooks in the stock cluster audio module (`AbstractAppConnectorAudio`: `updateCurrentStation`, `sendCurrentStationProperties`, `updateActiveSource`, `updateActiveInfoState`; `AudioApplicationInFocusHandler.updateAudioFocus`), logged by `Pcm4acSmiProbe` as `np bap ...` (CarPlay app 3 only, lengths and states, no text). Both classes are byte-identical in the US and CN stock jars (pinned sha256 in PatchNp). Jars: CN `a21983b4`, US `ddd40937`; `package_region.py` accepts the two classes only together (NP_CLUSTER). |
| 0.7.15 | — | Hook `fdb797df` (stamp 2026-12-25_v0715r1, `wireless-us/v0715-hook-telephony.patch`, home `pcm4-v0715-hook` = `pcm4-v0714-hook` plus the patch). Phone and call state like wired: iAP2 0x4158 (CommunicationsUpdate: signal 0-5, registration, airplane, carrier) and 0x4155 (CallStateUpdate: number, name, status, direction, UUID; up to 7 calls by UUID, else number) are merged and queued into stock dio_manager on the proxy registration now-playing already uses (slot +0x20 phone event 0x50, slot +0x24 call event 0xa0; payload at event+0x1c: phone +0 signal, +4 registration, +8 airplane u8, +0x0c carrier; call +0 number, +0x28 name, +0x50 state, +0x54 direction, +0x58 UUID; strings via `util::UnicodeString8::setString(text,3,0,false)`; iAP2 status 4->1, 5->2, 1/2/3->3, else 0). The four functions sit at fixed offsets below `np_elapsed` (phone payload -0x38, phone queue -0x80, call payload -0xb8, call queue -0x100) and are accepted only if each signature, the getter allocator (`mov r0,#0x50`/`#0xa0`) and the queue tail branch (same target as the track queue) match; checked on all 7 stock dio_manager files (`test_dio_symbols.c`), else off. Session open resends phone and calls; close ends every live call (state 0), since dio keeps a call map. Logs `tel ...` with counts, enums and lengths only. HMI add-ons (CN `13045258`, US `263972a7`): the 0.7.13 jars with `Pcm4acPage*` and `Pcm4acWirelessFix` rebuilt (unchanged sources rebuild the shipped classes exactly; US page through `us-page.patch`), then `PatchTel` and `PatchSrc` as in 0.7.14. `PatchSrc` now also wraps the direct `triggerSourceActivation(ActivationContext,Z)` call in `SourceController.slotsChanged` and `reactivateSelectedSource` (`Pcm4acSmiProbe.holdIpodActivation`: skipped only for an iPod slot while wireless CarPlay runs; `activateSource`, the user path, stays stock). `Pcm4acWirelessFix.autoDeactivate`: a wired CarPlay iPhone that the stock `AutomaticDeviceActivator$LastModeTracker` would set aside at start-up is activated instead (wired first; the SI adapter already refuses wireless while a wired connect is pending). `Pcm4acPage.back`/`leaving` count key presses and screen leaves into `/tmp/pcm4ac-hmi-input` (first 20 events, then at most every 500 ms; boot card copies it). Hotspot watcher: signal-only changes at most once a minute. The 0.7.14 jars stay known. Not yet car-tested. |
| 0.7.14 | — | New profile `mu0818` (MU0815 code rebuilt; see **MU0818 (0.7.14)**). Hook `39de99ba` (stamp 2026-12-24_v0714r3, `wireless-us/v0714-hook-mu0818.patch`, `v0714-hook-np-call.patch`, `v0714-hook-np-snapshot.patch`, then `v0714-hook-no-call-hold.patch`, home `pcm4-v0714-hook`; builds `d4a521ac` and `015b4a39` were never released). Empty snapshot: iOS answers every now-playing subscribe (0x5000; the add-on sends 3-4 per connection) with a snapshot whose text attributes are all empty, and the bridge took it as a track, so a later one cleared the song and iOS does not repeat unchanged text; now a persistent ID of 0 is no ID, and without an ID empty text and a zero duration are not updates (stock mm-ipod's PPS object merges the same way). Cluster track: the receiver bridge holds now-playing until the phone's SETUP for the main screen stream (type 110) or 15 s, then sends the whole track; a track with no title is never sent; the first 10 sends log field lengths only (WARN "NP"). Replay on cluster focus is stock (`TerminalModeBapCombi` `CachingEventListener`). Call at start: the HMI writes `/tmp/pcm4-bt-call` (`1`/`0`, on change) from the stock global telephone state (`PatchTel`: `TelTerminalModeHandler.updateGlobalTelephoneStateProperty` calls `Pcm4acSmiProbe.telState`), for a call hold in the hook; the hold was taken out before release (`v0714-hook-no-call-hold.patch`: it kept Bluetooth and CarPlay up together against Apple's flow and did not stop the session start during a call), so nothing reads the flag; the stock Bluetooth during an iPhone call is being reviewed first. Cable plugged in during wireless CarPlay: iOS keeps CarPlay on Wi‑Fi (Apple WWDC17 session 717: a running session is not interrupted, and the car must not switch device on its own), so the cable is an iPod/charging link and stock switched the audio source to it (no sound). `PatchSrc` hooks the stock `SourceController`: `checkAutomaticSourceChange` returns early (`Pcm4acSmiProbe.holdIpodSwitch`) when every inserted slot is an iPod (media type 24) and a WLAN CarPlay device (connection type 2) is in state STARTED; `ipodAMIandA2DPSwitch` (Bluetooth audio moved to the iPod) returns early (`holdIpodBtSwitch`) in the same state. USB sticks, SD cards, a manual iPod pick and charging stay stock; a second iPhone on the cable is held the same way. The first 20 holds log one line each (no names). Logging kept: `carplay-child.sh` start lines (mode, pid) in `/tmp/carplay_wrapper.log`, hook "phone TEARDOWN" lines. Boot-card logs at 1, 3, 5, 10 and 15 min, now with `carplay_wrapper.log`. HMI add-ons: 0.7.12 jars, then `PatchTel`, then `PatchSrc`, with the probe rebuilt (first-10 track-length lines, wireless session state, iPod hold) (CN `f61fa1e2`, US `8a3e6654`; host test `wireless-us/hmi/Pcm4acIpodHoldTest.java`); the 0.7.12 jars and the first 0.7.14 build without the iPod hold (CN `79877c2d`, US `c6d85602`, never released) stay known. SI adapter `702c9fd0` (MU0818 header). Not yet car-tested. |
| 0.7.13 | — | Hook `0e4f6114` (stamp 2026-12-24_v0713, `wireless-us/v0713-hook-np-btgate.patch`, home `pcm4-v0713-hook` = `pcm4-v075-hook` plus the patch; exports identical to `4a97e490`). Receiver bridge now-playing merge keyed on the iPhone's persistent track ID (MediaItem attribute 0): a title arriving after its artist no longer wipes artist, album and duration; a new ID alone re-sends the cleared track (replay tests). The `disableBluetooth` gate opens once phone iAP2 data has arrived over Wi‑Fi (iAPChannel or DataStream 130) with the daemon connected; the iAPSendMessage count is no longer required (DataStream 130 phones never add to it and a daemon reconnect resets it). Forwarded, dio enters the stock BT CarPlay mode (`ActiveNonDeviceSmartphoneMode`, Generic preparator: every BT device disconnected and refused) and the telephone forces NAD data mode, as with wired. Forward and defer lines are WARN. Every other component and both add-ons as 0.7.12. Not yet car-tested. |
| 0.7.5 | — | Two more firmware profiles: `mu0816` (MU0815 relinked; seen on a JP-market car) and `mu1101` (MU1394 relinked; seen on a CN-market car), each with its own SI image, btstack graft, stock and wired dio_manager and identity; hook (`4a97e490`) and SI adapter (`0dd0daf9`) rebuilt with their rows (the four earlier profiles resolve as before). Install records the mm-ipod size of the RAM stock copy while the per-boot launcher link is in place, so the first boot after Install skips the firmware hash (`ident_sizes`; `ident_profile` no longer overwrites the caller's `ident_now`). New profiles are named by MU only. Boot audio hand-back (0.6.15) on every profile: `boot_audio_handback=on` and the `pcm4ac-boot-audio-handback` marker in us-mu1476, cn-p1502-mu1502, er-k5126-mu1394 and mu1101; MU1476-family add-on `3e889cab` (the 0.7.0 jar `e8356aca` stays a known upgrade). Marker and flush rules as on MU0815. Settings page in Japanese (`Pcm4acPage$Text` column `ja`, PCM language ja; MU0815-family add-on `461ed2fe`, 0.7.0 jar `05138ed9` a known upgrade; the MU0816 unit carries `UniversNextForPorsche*-J.ttf`). Profile ids are the MU only: `mu0815`, `mu1476`, `mu1502`, `mu1394` (were `cn-k0816-mu0815`, `us-mu1476`, `cn-p1502-mu1502`, `er-k5126-mu1394`); card names follow; `pcm4-mm-ipod` `49f6c417` and `libpcm4-iap2-rgd.so` `1e24a67d` are the r5 sources rebuilt with the new names in their log lines. Log card: `startup-log.txt` (system log channel BENCH_Startup, taken when the request is seen, every 20 s to 120 s and at each snapshot, merged without duplicates, first 1500 lines) and, when `/tmp/startupFinishedFlag` is absent at 120 s, `hmi-threads-120s.txt` (`pidin -p j9`; no signal is sent to the HMI). Host tested only. |
| 0.6.2 | — | CarPlay settings page only (stage7 add-on; native binaries, stage6 and the GEM unchanged from 0.6.1). While the page is open the car picture is the stock System settings cockpit for the car type (`SettingsScreenFactory$103` bitmaps, CN 16 / ER 17 / US 21 / P1502 22 types) with a dark fade under the list from stock bitmaps 600150 and 1578; the right cluster dial shows our own preview of the current Cluster view (map, instructions or both; PNGs drawn by `wireless-us/hmi/mk_dial_art.py`, embedded in the add-on as `Stage7PageArt`, written to `/tmp` and loaded by file URI), hidden when Cluster CarPlay display is off or the settings are unknown. Any missing bitmap file, unknown car type or unwritable preview falls back to the stock car picture (0.6.1 look); `/tmp/pcm4-stage7-health` says `cockpit N types` or why it is off. The Cluster view item shows only the mode ("Tap to change" removed). New stage7 add-ons: US `ac13a861…`, CN `acc900b9…`; the 0.6.0/0.6.1 ones (`bc469025…`, `c3d71700…`) stay known upgrades, so GEM "Install or upgrade CarPlay" upgrades 0.6.1 with one press and one restart. Not yet car-tested. |
| 0.6.4 | — | Wireless voice rate. Stock libairplay offers duplex voice input 0x10 (16 kHz mono) on CN, US, ER and P1502; the wireless advertisement replaced any input with Opus 16/24/48 kHz and the hook opens the stock microphone/phone path at the negotiated Opus rate, so a 24 or 48 kHz choice ran the 16 kHz voice path at the wrong rate (CN report: recorded voice on a call sounded strange; Log-0.6.2 showed the call on stream 100, 122–175 s, Bluetooth profiles already dropped). `advertisement.c` now offers only the Opus rate matching the stock input (`voice_rates.h`, host test), logs `voice input: Opus limited to the stock voice rate`; output masks unchanged. Hook `ec000135…` (stamp 2026-12-18_v064, `wireless-us/v064-hook-voice-rates.patch`). Note: the ER second-finger site (`er-r6f-hook-pinch.patch`) is in no shipped hook: it was edited into the tree after `f518b4ee` was built (verified by rebuilding f518b4ee byte for byte from the r6 pinch.c). HMI add-ons as 0.6.3. Not yet car-tested. |
| 0.6.5 | — | Boot-time SD check for the CN black-screen reports. `pcm4-bootcard.sh` (installed, in payload) is started once per boot by `boot.sh` as its own detached, low-priority process (`nice -n 10` when present; RAM marker `/ramdisk/var/run/pcm4-bootcard`, state in `result.txt`/`pid` there, shown by Collect `bootcard.txt` and recover.sh). Nothing in the boot path waits for it; components start as in 0.6.4. It polls SD1/SD2 for up to 20 s: `pcm4-log.txt` → snapshots at 60/180/300 s to `pcm4-tests/bootlogs/boot-NNNN/` (card counter, 2 MB cap, keep 20, sync, privacy filters, SD-only remount; each snapshot also has `callbacks-hook.txt` = SMI/BT callback and hook logs with IDs/names/routes filtered, `pcm4-db-settings-a/-b`, add-on jar sha256 vs this version, and `display-NNNs.txt` = `dmdt gc`/`gs` (read-only queries, only the disassembled CN dmdt `b6aafec2…`, 5 s bound) plus filtered slog StartupState/Lastmode/DisplayManager lines; persisted lastmode/activeDevicePreference need a stock persistence client and are not captured); `pcm4-restore.txt` → rename to `-done` first (read-only card: skipped), wait 60 s, then GEM Restore stock (`carplay.sh restore`) from a verified RAM copy of the installed `restore-kit/` (card code never runs), log `pcm4-tests/logs/restore-at-boot-NNNN.txt`, stock at the next restart. No flash writes except the restore. Card inserted after boot: ignored until the next boot. Hook as 0.6.4. CAR settings page fix: 0.6.2–0.6.4 (`c48b5021…`/`a1b75cd3…`) threw NullPointerException in `MultiLine.splitText` because `Stage7Page.Panel.<init>` set row descriptions before the stock screen connected the widgets (terminal null), so the entry was rolled back (emulator-proven); `Row.describe` now keeps the text pending until `getTerminalImpl()!=null` (applied from `refresh`/`show`), and ERROR health lines carry the top stack frame. Stage7 add-ons CN `8bfebd29…`, US `05df2ba0…` (`build-region-hmi.sh`, home `pcm4-v065`; stage6 unchanged `ff0a43b0…`/`7a734036…`); the 0.6.3/0.6.4 ones are known upgrades. Host tests `wireless-us/test_bootcard.py`, `Stage7FlagsTest` (stub MultiLine throws like the OEM one before connect). Not yet car-tested. |
| 0.6.6 | — | Fixes only. (1) Cluster view popup (emulator-proven, `emulator/repro/results/v065-popup/`): `Stage7Page.Popup` never set a renderer, so its labels found no parent drawable and the first paint threw NullPointerException in `LabelRenderer.initRoot`; it now sets `WidgetContainerRenderer` after `setWidgetName` as stock containers do (audit: every other container we build — page list, rows, H/VGroups, MultiLine, popup list — already had one; the cockpit adds only Images to stock parents). Taps on the open popup fell through to the page rows (the page is added before the popup and the stock dispatch walks children in order): `Panel` now passes `touchScreenPressed/Released/Moved/Flicked` on only while the popup is shut, without consuming. Stage7 add-ons CN `667e4f9f…`, US `a96195b7…` (home `pcm4-v066`; stage6 unchanged); `Stage7FlagsTest` stubs now paint (a Label under a renderer-less container throws) and dispatch touch, and fail on either half of the fix removed. (2) Wireless teardown crash (CN cores 0.6.2–0.6.5: AirTunes clock freed twice or while joined): shared `libpcm4-carplay.so` `aa60e1b9…` (`wireless-us/v066-pcm4-teardown-gate.patch`, `native/pcm4_airplay_hook.c`: one thread tears a session down at a time, a concurrent full teardown waits ≤3 s then skips stock, the retired reference is released after the slot is free); home `pcm4-v066-native/fix`, the unpatched tree (`repro`) rebuilds `890aba15…` byte for byte. Every region (CN, P1502, ER, US) ships this one library as both the wireless Alt Screen and the wired stage6/stage7 library, so one rebuild covers all four; `890aba15…` is a known wired library. (2b) Last-mode guard (field: ~10 black boots in a row after a shutdown on our page): on each page open (`Panel.show`, once per open, never in a constructor), if `ILastmodeHandler.getLastmode(-1)==7` (CAR) the page calls stock `setLastmode(-1, 40, true)` (Home, only if `isValidLastmode(40)` and not an audio last mode; else the current audio source `getLastmodeAudio(-1)`), the same call stock makes when an app is reached: `StartupState.setLastmode` stores the app, sets the initial-application model value and writes the persisted last mode; no app is started and the screen stays. Health line `OPEN CarPlay page; LASTMODE 7->40` / `LASTMODE keep N` / `LASTMODE ERROR <frame>` in `/tmp/pcm4-stage7-health`. `ILastmodeHandler`, `IFrameworkAccess`, `LastmodeHandler`, `StartupState`, `AppStateManager` are identical (javap -c) in the CN, US, P1502 and ER stock jars, so it is on for all four. Emulator prototype `emulator/repro/emutap/LastmodeGuard.java` used `requestAppStart(audio)` instead. (3) Known add-ons: the 0.6.5 ones (`8bfebd29…`, `05df2ba0…`) and the third-party "p8 mod" CN add-on `c78e99e5…` (its US/P1502/ER add-on is our `a1b75cd3…`); none of that mod's script changes are taken. Hook `ec000135…` unchanged. Not yet car-tested. |
| 0.6.7 | — | Boot-time SD card check (0.6.5 `pcm4-bootcard.sh`: `pcm4-restore.txt` restore, `pcm4-log.txt` 1/3/5-min logs) also on Alt Screen only (wired) installs; field: the 0.6.5 log of an Alt-only boot said "not installed" because only the wireless `boot.sh` started it. `carplay.sh` (install and alt-only, after the wired step) copies `pcm4-bootcard.sh` and the restore files it builds its RAM kit from (qnx-tools, pcm4-verify, region.conf, dispatch/, restore-kit/, saved-profiles + saved-pf/), each checked against the card's `payload.sha256`, to `/mnt/app/root/pcm4-bootcard/` with that subset as its own `payload.sha256`; a check failure only prints a note (the wired install stands); the same card again rewrites nothing; `carplay.sh restore` removes it after the wired revert. The wired `lsd.sh` (stage6/stage7 full; `package_region.replace_wired_lsd`, v0.4.2 wired `13c23606…` stays known, new digest in the registry and the identity rows) gets lines appended after the j9 start: if the copy exists, `mkdir /ramdisk/var/run/pcm4-bootcard` (the gate the wireless `boot.sh` uses) and a detached `nice -n 10 sh …` — one copy per boot whichever launcher comes first, lsd.sh never waits and ignores the watcher's failure. Timing unchanged (card at start, decided by 20 s, 60 s before a restore). The script finds its own folder (`$0`): the wired copy verifies and builds its kit from its own files; the restore is `carplay.sh restore` from that kit (wireless step: nothing installed, wired `stage7-revert-stock`, as GEM Restore stock). Logs without wireless: identity "Alt Screen only (wired CarPlay, no wireless) vX", wireless flags skipped. HMI, hook and native library unchanged from 0.6.6. Not yet car-tested. Settings page (HMI): the page no longer stays on "Saving…" with greyed rows. Root cause: `setInvalid` only marks widgets and idle rendering is off, so a refresh from the database callback after the last stock repaint never reached the screen; every refresh while open now asks for a frame (`Widget.requestRedraw` = stock `FocusManagerPorsche.redraw`, plus `delayedRedraw` after a save, `AbstractWindow.postRepaintEvent` fallback). Safety nets: a refresh queued longer than 1 s is posted again, `refreshQueued` is cleared in `finally`, status + rows + list repaint explicitly, and while a save is shown one timer re-checks through the HMI dispatcher every 700 ms until the page shows the finished state or closes (none when idle; `Stage7FlagsTest` drops the first posted event and counts redraws). Dial preview PNGs are written in place and read back (j9 `File.renameTo` fails on the unit, so 0.6.2–0.6.6 never showed the preview). CAR list entry shows a stock-style subtitle ("Cluster map and options" / 仪表盘地图和选项), set only after the stock tree is connected. Fade = stock only: our ramp + 2× shade layers removed; the stock CAR `gradientOverlay` (CarScreenFactory$166, 600150 at 0,50 800×360, the same gradient as the System page) is required above the car picture or the cockpit stays off. Cockpit cropped at the bottom bar (StatusBar top y 410, CarScreenFactory$206): 598×348 with SCALE_NONE at align 0,0 (1:1, no rescale; previews unchanged) — field: the console showed through the bar's left side. Short one-line labels in all 7 languages (e.g. 仪表盘地图 / 在仪表盘显示地图; 车辆数据 / 续航和油量 · 重连后生效), each measured ≤ 438 px at the description font; render `private/ui-check/v067/`. |
| 0.6.8 | — | Settings page: (1) the cluster-view popup is no longer covered by the dial preview (hidden while the popup is open; the popup is re-ordered to the last child of its screen at show time). (2) The dial preview fits the visible face of the right dial: per car type the dial disc (circle D, inner edge of its ring) minus the neighbouring housing (circle T), plus a straight cut on GT cockpits, fitted to the stock highlight overlay ($102) — numbers only, `wireless-us/hmi/dial-masks.json`; 9 masks, 1-px soft edge inside. (3) Fade: the CAR screen's `gradientOverlay` is a cached shared ref widget that is not drawn on this screen, so 0.6.7 showed the cockpit unfaded; 0.6.8 adds its own copy of the System page fade (`pcm4-stage7-fade`, as SettingsScreenFactory$60: 1100203, else 600150, at 0,50 800x360) above the cockpit and preview, and hides the CAR one while shown. Simulated per-column luminance under the list equals stock System > Units. |
| 0.6.9 | — | Cluster profile (Standard 448 / Cayenne 958: 240×256, safe 32,17,186,211 (replaced in 0.6.11), 110×110 mm) as a settings row plus GEM Advanced items; the row-subtitle fix. Per region only the wired renderer differs (the v0.4.3 build of its v0.4.2 base: CN `eb1f1e6a`, ER `1d347b17`, US/P1502 `c8e71b7b`; config `wired_runtime*`). The library and HMI changes are region-neutral. |
| 0.6.10 | — | Settings-row subtitles are two plain Labels instead of a MultiLine (the fix for empty subtitles on first entry); the OPEN health line gains `subtitles=n/m`. Only the stage7 jar changed (CN `097bb22c`, US `4e801fcc`); this is region-neutral. |
| 0.6.11 | — | Cayenne safe area 56,25 128×206 (standard scaled; inside the dial). CAR-list entry subtitle as two Labels. Subtitle heights 42/72 (items 90/120) follow the line count as the stock MultiLine. Library and stage7 jars changed; all region-neutral. |
| 0.6.16 | — | Pairing window, all four profiles. The car is no longer offered to a new iPhone on its own: (1) a long press of the voice key (stock `SDSHMIListener.keyPressed`, button 1400002, only when no CarPlay device is active; native voice keeps running) or (2) the new first settings row "Connect Wireless CarPlay" opens a 3-minute window. `Pcm4acPairWindow` sets `DSIBluetooth.setAccessibleMode(4)` (visible) and restores the previous mode (3 when unknown) when the window ends, unless the mode was changed in the PCM meanwhile. The window ends on a new bond (`Pcm4acBluetoothProbe` tags that probe line ` pair`; a bond while the PCM itself is visible, modes 4-6 from the stock Bluetooth menu, is tagged too, so pairing from the PCM Bluetooth menu still gets the prompt), when a CarPlay session starts, on timeout, or on a second tap of the row. The row subtitle shows the state (Visible · m:ss · tap to stop / Paired - starting CarPlay / CarPlay connected / Timed out / Stopped / Bluetooth not ready / Wireless CarPlay not installed). The "Back to vehicle settings" row is removed (hardware Back closes the page). Hooks: `BTDSIController.updateAccessibleMode` / `responseSetAccessibleMode` (mode tracking), `SDSHMIListener.keyPressed`. Window file `/tmp/carplay_pair_window` (a stale one is restored after an HMI restart); log `/tmp/pcm4-pair-window.log` (evidence and boot card). Daemon (`wireless-us/v0616-daemon.patch`, `22ecd3d3`): a new-peer probe dials a phone that is not `known=`/`last_used` (either byte order) only when tagged `pair`; log `[wireless-bt] not dialling new phone …: bonded outside the pairing window`. `/mnt/persist/pcm4-wireless/pair-window.disabled` restores the old rule. Known phones and phone-dialled redials unchanged. Jars: CN `2b4f9a99`/`53a1bc0c`, US `ba51bfe4`/`375934f1` (US also for P1502 and ER); the 0.6.15 CN and 0.6.14 US jars are known upgrades. The wired v0.4.x page generator (`wired/settings-page/v043/make_wired_page.py`) matches the pre-0.6.16 Stage7Page source and needs updating before its next use. Also `pcm4-bootcard.sh` `card_writable` probes in a subshell: a failed `: >` redirection ended the script under dash (home's `sh`) on a read-only card; `test_bootcard.py` now passes on home. Cards: universal `4699ae98`. Gates (all on home): daemon `cargo test` (200, incl. 2 new gate tests), both HMI builds with every Java test incl. new `Pcm4acPairWindowTest` and -Xverify:all, package_region, gem_gate on all five cards, test_bootcard, test_identity_fast, shasum -c. Not yet car-tested. |
| 0.6.15 | — | MU0815 only (`boot_audio_handback=on`, marker `pcm4ac-boot-audio-handback`): saved CarPlay audio (48, or 43) left by a wireless session is handed back. (A) `PatchBootAudio` routes the saved audio of `LastmodeHandler.restoreLastmode` (that call site only; `writePersistentLastMode` untouched) through `Pcm4acBootAudio.boot`: with our marker (NS 20547 key 1295253508 = `0x57410001`) set it becomes `lastAudioContext` (NS 1008 key 2) when that is a valid audio app, else 1 (radio); an unreadable marker keeps stock. (B) On the first CarPlay audio focus after boot, with no CarPlay session started and the marker set, stock `AudioManager.releaseAudioFocus()`; off after that focus or once any session starts. Marker set and flushed (`FwServices.flushStorage`) when CarPlay audio takes focus with a live wireless session; cleared and flushed when a wired session takes it; cleared without a flush on focus loss. Log `/tmp/pcm4-boot-audio.log`; the boot card also keeps AudioManager/AudioFocusClient/StateHandlerImpl/CarPlay DSI lines. CN jars `395d499e`/`73acf58c`; other regions unchanged. |
| 0.6.3 | — | Black-screen prevention and evidence (CN MU0815 intermittent black centre screen after the logo; HMI otherwise alive). `ProjectionBridge` is now built from `hmi/src` (with `pcm4ClusterOwned()` in the source) and swapped into both add-ons by `build-region-hmi.sh`: the display watchdog takes the stock display-manager monitor only after the main screen (terminal 0) has had its first switch plus 5 s (60 s fallback), and never while idle (no CarPlay heartbeat and the cluster not ours); health gains `gate`, `main_seen`, `owned`. `Stage7Page` writes `/tmp/pcm4-stage7-health` `OFF page flag …` or `SKIP CAR screen already initialised` when the entry is not attached. `Pcm4acVehicleData` overwrites its /tmp files in place (no delete gap). Collect adds `hmi-display.txt` (watchdog health twice 10 s apart, page health, HMI trace, switches, DB health) and names the installed add-on (stage6 = no page). `boot.sh` logs how long each held stock service waited. The card's wired `complete.sh` keeps `pidin ar` in /tmp and deletes it (it held the VIN). Add-ons: CN `ff0a43b0…`/`c48b5021…`, US `7a734036…`/`a1b75cd3…`; the 0.6.2 ones stay known upgrades. Not yet car-tested. |
| 0.6.1 | — | Simpler GEM and one-press install, upgrade and restore (`carplay.sh`); no binary or add-on changes from 0.6.0. The card carries only the project trees, the GEM screens and the READMEs: the M.I.B. toolkit of the base card is gone. Not yet car-tested. |
| 0.6.0 | — | New CarPlay settings page (stage7 add-on only; native binaries and stage6 unchanged from 0.5.0): stock CAR settings layout beside the model's car picture, 3 items a page with two-line descriptions, cluster view chosen in a popup laid out like the stock options popup, save status in the title bar, en/de/fr/it/es/zh-CN/zh-TW. New stage7 add-ons: US `bc469025…`, CN `c3d71700…`; the 0.5.0 ones (`0b50060d…`, `dd45be68…`) stay known upgrades. Not yet car-tested. |
| 0.5.0 | A21 r6f | Universal card with four profiles (CN K0816, US MU1476, CN P1502, ER MU1394). Binaries identical to r6f; only the version text differs. |
| (none) | A8–A21, A21 r2–r6e | CN bring-up and the earlier shared and universal cards; see PROJECT_TRANSFER.md |

From 0.7.0 the marker files, scripts and the feature note are `pcm4ac-*`
(see **Names on the unit** below); the hook build stamp `2026-12-17_r6f` inside
`libcarplay_hook.so` stays.

## Adding a region

1. Extract the factory identities and the stock iap2.cfg. Put `private/analysis/region-iap2/<region>-iap2.cfg` in place for `test_region_iap2_align.sh`.
2. Start from the region's saved-firewall base card. Graft btstack with `btstack_patcher_pcm4_mu1476.py patch` and the shared blob.
3. Check the SI cave layout and the +88 polarity. Only MU0815 takes the state-18 release.
4. Check the dio `sendTouchScreenHIDReport` call site and add a row to `dio_sites[]` in the hook, or set `touch_second_finger=off`.
5. Build the HMI add-on with `wireless-us/hmi/us/build-region-hmi.sh` (HMI agent).
6. Write `regions/<region>.conf`, including the `identity_*` values from the region's app and mifs extracts, and run the gates listed in PROJECT_TRANSFER.md.
7. Check the `libairplay.so` row in `native/pcm4_airplay_hook.c` with `tools/validate_pcm4_hooks.py`, and the alt-bridge fingerprint slots of the region's `airplay210.profile`.
8. Add the region to `UNIVERSAL` in `package_region.py` and extend `test_universal_card.py`.

## US car test plan

0. Universal card: "Check firmware profile (CN or US)" must print `Region: US MHI2_US_POG11_K5186_1 MU1476 (mu1476)`. If it says REFUSED, send `pcm4-select/detected.txt` (paths and sha256 only).
1. Run Install Wired CarPlay + Alt Screen, restart, run Install Wireless CarPlay, restart. Then check:
   - wireless connect;
   - `region.txt` in evidence says `mu1476` and the detected region;
   - `runtime.log` has "Identity: all firmware files match" and the seconds it took; the boot is not visibly slower.
2. AAC media plays through nvmedia: the runtime log says "nvmedia AAC-LC ready".
3. Disconnect and reconnect several times. SI cleanup must reach state 18 and recover without the release. Watch for a wedge (no event 19).
4. Two-finger pinch in Maps: the hook log shows "two-finger touch: dio_manager touch report layout matches".
5. iAP2: the wired overlay is active and the phone offers wireless CarPlay after a cable plug-in. Check vehicle data (range, temperature, speed) and motion, the EAP app channel, and the dashboard on TCP 28510.
6. Car name follows the rule above (source label in evidence). Rename the PCM Bluetooth name and reconnect.
7. Native PF order after a cold start (no PF busy errors). The HMI popup and settle behave for a new phone and for a known phone.
8. Wireless Alt Screen: the cluster map/instruction view shows during a wireless session and survives disconnect/reconnect (A15/A16). The runtime log shows the PCM4 library with "US K5186_1 / MU1476" and the hook's alt-bridge claim.
9. Cluster map zoom (A21 r3), wired and wireless: CarPlay map on the cluster map page, right roller press, map menu, untick Auto zoom, "Man. zoom", press, turn both ways, Back. The CarPlay map must zoom one step per detent and the cluster must leave the menu normally. If the direction is reversed, put `on` in `/mnt/app/root/pcm4-projection/cluster-zoom-invert` and reconnect. With the switch off, or on another cluster page, the stock cluster map zooms instead. Send `cluster-zoom.txt`.

## GEM (0.6.1)

`PCM4_CarPlay`: Back up CarPlay recovery files; Install or upgrade CarPlay
(wired + wireless); Install Alt Screen only (wired CarPlay); Restore stock.
`PCM4_CarPlay_Advanced`: installed version and next step, last action
result, collect logs, restore factory firewall, verify SD1 writes, and on
the universal card Check firmware profile. The one-press actions run in the
background (`entry.sh`) and `carplay.sh` on MMX; it only calls the verified
installers, in this order:

| State on the unit | Install or upgrade |
| --- | --- |
| Nothing, or wired only | Wired install (`wired-install`) unless this card's is already in place, then one wireless trial (`manage.sh test`). Restart, connect wirelessly, press again. |
| Trial running, this card's build | `manage.sh install` (needs the verified session, as before). No restart. |
| Trial ended, or staged from another build | `manage.sh reset`, then as from nothing. |
| Installed, another wireless build | `manage.sh upgrade-check` (nothing changes), `manage.sh upgrade`, then the wired install if needed. One restart. |
| Installed, this wireless build, other wired files | `manage.sh pause` (runtime stops for this boot), wired install. |

`manage.sh upgrade` checks the installed build against its own
`payload.sha256`, the saved stock services against `factory.sha256` and the
saved firewall rules against the installed build's `pcm4ac-firewall.rules`; any
difference refuses with nothing changed. Then wireless stops, the stock
services go back, the saved rules are replaced (`saved-profiles.sh upgrade`),
the build is swapped (`pcm4-wireless.new` → `pcm4-wireless`, the old one via
`pcm4-wireless.old`, recovered by the next manage.sh run if cut between the
two renames) and the new dispatchers go in. Pairing and `enabled` stay. Until
the last step the services are stock, so an interruption leaves wired
CarPlay. The wired installer's wireless interlock lets `carplay.sh` through
(`PCM4_CARPLAY_ONE_PRESS=1`) only while no wireless runtime runs. Alt Screen
only and Restore stock run `manage.sh reset` first, then the wired install or
`wired-restore`. `/mnt/persist/pcm4-carplay/installed` records the
version, region and package a card installed (status only; the checks use
the manifests). Host test: `test_combined.py` (`one_press`).

## Cluster profile (0.6.9+)

The `standard|cayenne` cluster profile needs no per-region data:

- `DisplayController.switchToTargetContext` (the stock Cayenne kombi crop 448→0,0,240,257 for mapped car type 9) is byte-identical in CN MU0815, US MU1476, EU/ER MU1394 and P1502.
- `CarModelAndTypeMapper` maps class 5 / derivate 6 / supplement ≠3 to type 9 in all four. Supplement 3 maps to type 10, which is not cropped. The mapper classes differ only by newer car types, none of them 9 or 10.
- The hook, the runtime and `Pcm4acSettings` are region-neutral.
- Safe area: v0.4.3–v0.4.5 and 0.6.9–0.6.10 used 32,17 186×211, taken from the unreferenced `LayoutProviderPAGKombiCayenne`; all four of its corners are outside the round dial. v0.4.6 and 0.6.11 use 56,25 128×206, which is the standard safe area scaled by 240/448 × 256/448. Its corners sit at ≤0.933 of the ellipse with centre 120,128 and radii 120×128; this is unit-tested.
- Physical size: v0.4.3/v0.4.4 advertised 59×63 mm for cayenne; v0.4.5 and 0.6.9 advertise the standard 110×110 mm (the 958 window is the same physical size).

For a new region:

1. The cluster profile is in `native/` (`pcm4_cluster_display.h`); the shared hook needs only the region's `airplay_profiles[]` row.
2. Recompile `wireless-us/hmi/base/Pcm4acSettings.java` and check that it rebuilds byte-identical to the class in the region's add-on JAR.
3. The settings page is `wireless-us/hmi/Pcm4acPage.java` for every profile; CN-family firmware uses `GT4_AS=0` and reflection on `inited`, the others `GT4_AS=17` and `isInited()`.


WLAN coding utility (repacked into 0.6.15 and 0.6.16, same versions): `wireless-us/wlan-coding.sh`, GEM Advanced `wlan-status` / `wlan-enable`; stock `/eso/bin/apps/pc` writes the M.I.B. `wlan -a 1` keys; host test `wireless-us/test_wlan_coding.py` (run on home). Every later version must keep both Advanced items (`GEM_ADVANCED` in `package_region.py`).

0.6.16 r2 (repacked in place): in the pairing window a Bluetooth-connected phone (probed at open) and a reconnecting bonded phone are tagged `pair`; daemon unchanged, still refuses denied=. Jars CN 8fc7f01a/0c3b1631, US ceba4b35/3b1922f6; first 0.6.16 jars kept in hmi_known_addon_sha256 and private/releases/pcm4-wireless-v0.6.16/hmi/{cn,us}-r1/.
