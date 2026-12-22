# Porsche PCM4 US MU1476 to CN K0816 / MU0815 port

The CN Full R2 package targets firmware train `MHI2_CN_POG11_K0816`
with software version `0815`. Use the exact firmware files to establish
compatibility. A PCM reporting `P0815` or hardware revision `053` still
needs to pass the file identity checks. The [CN SD card guide](CN_MU0815_COMBINED_SD.md)
covers operation. This note records the engineering work behind the port.

## Firmware and wired Alt Screen

1. Extract the application and boot images from the correct firmware.
   Inventory the stock `dio_manager`, `lsd.sh`, active `lsd.jxe`,
   `libairplay.so`, `libnvss_video.so`, libc and libsocket. Compare the files
   across image variants before using one as the build baseline. The six
   extracted wireless components and Marvell driver agreed between the
   saved CN `50` and `70` application images.
2. Recheck the loader patch against the CN DIO ELF. The wired installer
   replaces `dio_manager` with a CN build of the stock executable patched
   to load the auxiliary hook. Check that its size and interpreter are
   preserved and that the only added ELF dependency is the project hook.
   Check the seven AirPlay hook entry points and their expected ARM words
   against the CN library. Resolve the four stock crypto entry points
   again against that same library.
3. Pin the CN AirPlay and NvSS library identities. The offline candidate
   retains output 0, displayable 60, context 900 and local port 19820
   from the US display configuration. Verify ABI/import compatibility
   against the CN runtime and validate display ownership and geometry on
   the physical PCM. Cross-build the verifier, renderer and DB-aware hook
   on `home` using the QNX 6.5 ARMv7 toolchain.

The original CN wired port workspace is `private/cn-k0816-port/`.
`firmware.json` pins the stock file identities. `native/pcm4_airplay_hook.c`
and `native/pcm4_profile.h` hold the actual CN offsets and hashes.
`build-native.sh`, `native-static-check.json` and
`display-adjacent-checks.json` record the build and static checks.

## Java, language, and CAR settings

Convert the exact CN `lsd.jxe` to a build-time class JAR. Review the
four patched OEM classes against it: the Porsche display manager,
`StorageAccess`, `CarScreenFactory` and `ScreenWidget`. Recheck each
patch seam and repin the class hashes before rebuilding the bridge, the
settings layer and the optional CAR page in that order. The stock JXE
stays in place and the patched classes load from the project add-on JAR.
The private wired workspace contains `pin-java.py`, `build-java.sh`,
and `out/class-hashes.json`. Use CN classes and the CN settings JAR
base for subsequent CAR page builds.

Build the page with UTF-8 Java sources targeting Java 1.4 class files for
PCM's J9 runtime. [Stage7Page.java](../wired/settings-page/java/local/pcm4/Stage7Page.java)
reads the OEM `LANG_COMPONENT_HMI` locale, falling back to the JVM locale
if unavailable. Chinese uses Simplified by default and Traditional for
TW, HK and MO. Other locales use English. The page recalculates its row
positions on each open to address the first two rows overlapping on
re-entry. Recheck landing-page placement, open/Back/reopen, focus and
locale changes against the CN JAR. Localized rebuild records are in
`private/stage7-localized/v2/`.

## Wireless

- Use the CN stock `btstack`, `smartphone_integrator`, `dio_manager` and
  `libairplay.so` as donor-port inputs. Resolve Bluetooth and SI graft sites,
  DIO owner and transport hooks, and the AirPlay 210.81 receiver profile
  against those files. CN differences included the FakeConnect listener
  field at offset `0x14`, a DIO manager allocation of `0x310` bytes, and a
  GPS callback taking one native string. Exercise the CN phone-record
  lifetime and exact-binary guards. The evidence, donor source snapshot
  and QNX build logs are under `private/analysis/cn-k0816/`, with the
  initial wireless checks recorded in `WIRELESS_MU0815.md`.
- Confirm the stock radio stack, hotspot interface and management-frame
  controls from the target image. The saved CN image contains Marvell
  SDIO 8787 firmware and `uaputl` with `sys_cfg_custom_ie` and `uap0`
  support. Radio state and management-frame behavior still need a live check.
- Review the target's stock PF profiles and active hotspot rules. Full R2
  uses a temporary, hotspot-scoped PF anchor with preflight/readback.
  Failed preflight selects the saved wired services. Exit and Reset remove
  the trial rules. A new firmware needs its own PF profile review.
- Apply [the Full R2 session receipt patch](../wireless-us/cn-session-receipt.patch)
  to the CN SI adapter sources and cross-build the adapter on `home`.
  Installation requires the live wireless service, firewall verification,
  and a same-boot receipt from the SI for an accepted wireless session.
  The R2 packaging and firewall scripts are shared with US MU1476.
- For CN local-only discovery when the car has no uplink, apply
  [the startup gate patch](../wireless-us/cn-uplink-fallback.patch) from the
  daemon crate directory and build `wireless-daemon` on `home` with
  `--features local-only-without-uplink`. Pass the result to
  `package_saved.py --install-only --uplink-daemon`. The daemon checks the
  factory uplink readiness indicators after the HMI startup gate. When the
  car reports no uplink it releases the cold-start gate on `0x8022`.

## Full R2 assembly and recovery

Use the `cn-k0816-mu0815` [wireless packaging profile](../wireless-us/package.py).
It checks the stock CN Bluetooth, SI and AirPlay identities and accepts two
exact DIO variants at install time, stock CN and the known project CN Alt
Screen build. The wired manifests also pin the DIO and HMI launchers and
the installer verifies the active AirPlay, NvSS and JXE before replacement.
Keep the known-variant registry for earlier compatible add-on JARs so the
installer can upgrade them and still restore the stock files.

For Full R2 assembly from separate inputs, use the verified localized CN
wired card, the CN wireless trial card, the rebuilt CN page JAR and the
rebuilt CN SI adapter. The packager verifies the input archives and
regenerates the wired variant manifest, known-variant registry and card
checksums. The shell variables below refer to those private inputs and a
new output path.

```sh
python3 wireless-us/history/revise_cn.py "$cn_wireless_trial_zip" \
  "$cn_r2_si_adapter" "$cn_full_r2_output" \
  --profile cn-k0816-mu0815 --wired "$cn_localized_wired_zip" \
  --page-jar "$cn_rebuilt_page_jar"
```

The shipped archive is
`private/releases/pcm4-wireless-release-2026-12-13/pcm4-cn-k0816-mu0815-carplay-full-r2-sd.zip`.
Its `pcm4-tests/stage6/BUILD_RECORD.json` records the pinned identities
and packaged page JAR digest. `SHA256SUMS_Full.txt` beside the archive
records the release digest.

## Verification

Use [the combined-card fixture](../wireless-us/test_combined.py) for
backup from stock and installed states, wired install from stock, upgrade
from the previous page JAR, wired/wireless interlock, Reset and exact stock
restore. Use [the firewall fixture](../wireless-us/test_cn_firewall.py)
for preflight failure and fallback, promotion checks and reset cleanup.
Review the archive manifest against the shipped file bytes. These checks
and JVM widget tests were performed offline. The first parked wireless
experiment remains on the US unit. CN still needs live J9 page and cluster
validation, hotspot and pairing checks, audio, reconnect, and USB takeover.
