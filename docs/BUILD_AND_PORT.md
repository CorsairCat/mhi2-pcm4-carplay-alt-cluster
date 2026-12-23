# Build the project and adapt it to another car

This source-level porting guide uses Porsche PCM4/MHI2 US POG11 MU1476 as
its baseline, with QNX 6.5 ARM code and a J9 Java 1.4 HMI. See the
[CN K0816 / MU0815 port record](CN_K0816_MU0815_PORT.md) for the changes
needed to build the CN wired and wireless release. A matching video
resolution or an MHI2 badge does not establish compatibility with another unit.

The public checkout contains original source and patching tools. It does **not**
contain the stock firmware, extracted libraries, converted OEM classes, completed
SD bundles or historical private build fixtures. The current release packager
uses those private inputs; a clean checkout cannot produce a full install ZIP
without preparing them. Keep derived packages in ignored `private/` storage.

For using an already-built package, read [installation through M.I.B.](INSTALL_WITH_MIB.md).

## Architecture and source map

```text
Stock CarPlay owner (dio_manager)
  + native hook: advertise auxiliary screen, negotiate stream111, decrypt
  + command/output workers: request phone UI, frame video to localhost
       |
       v
  pcm4-projection-runtime: receive complete AUs, submit decode, own NvSS surface
       |                          ^
       | readiness file           | shell supervisor launches/monitors renderer
       v
  Java ProjectionBridge: choose cluster context while readiness is fresh
  Java settings worker: persistent profile, snapshots for native advertisement
  Optional Stage7Page: add CarPlay controls to the stock CAR settings screen
```

The supervisor belongs to the stock CarPlay owner. It permits three renderer
launches in one supervisor lifetime, including the initial launch. A replacement
owner can start a new supervisor. A stream reconnect inside a surviving renderer
does not itself consume another launch.

| Area | Source / configuration |
| --- | --- |
| Target video/display properties | `profiles/pcm4-mu1476-display.json`, generated `native/pcm4_profile.h` |
| Firmware identity, hook sites and ABI | `native/pcm4_identity.*`, `native/pcm4_airplay_hook.c`, `native/pcm4_arm_hook.*` |
| Session keys and stock crypto binding | `native/pcm4_crypto.*` |
| Plaintext framing and renderer reconnect | `native/pcm4_video_output.c`, `native/pcm4_projection_runtime.c` |
| Display/decoder and frame ownership | `native/pcm4_mu1476_display.*`, `native/pcm4_nv_binding.*`, `native/pcm4_projection.*` |
| Readiness contract | `native/pcm4_ready.*`, `hmi/src/local/pcm4/ProjectionBridge.java` |
| Startup, supervision, rollback | `integration/`, `native/pcm4_autostart.c`, `wired/installer/complete.sh` |
| Persistent settings / advertisement | `wired/installer/java/`, `native/pcm4_db_snapshot.h`, `native/pcm4_safe_area.h`, `native/pcm4_command.h` |
| Optional CAR settings integration | `wired/settings-page/java/`, `wired/settings-page/tools/PatchStage7.java` |
| Complete SD menu and payload assembly | `wired/installer/tools/package-complete.py` |
| v0.4.2 wired repack and QNX lock cleanup | `wired/installer/tools/package-v042.py` |
| Wireless trial, saved firewall and GEM regression checks | `wireless-us/package_saved.py`, `wireless-us/gem_gate.py`, `wireless-us/test_cn_firewall.py` |

Some filenames/classes retain Audi names because the OEM framework uses those
names. Renaming them for branding would break class linkage. Existing upstream
attribution is in [NOTICE.md](../NOTICE.md).

## 1. Prepare the development environment

Use Python 3, Git, a POSIX shell, Clang, and an authorized Linux Docker build
machine. Native host tests use AddressSanitizer/UndefinedBehaviorSanitizer and
loopback sockets. Java builds use the pinned Java 8 container in the build
scripts, while emitted HMI classes target Java 1.4. They are different runtimes.

The current remote helpers use SSH alias `home` and workspace
`~/dev/pcm4-qnx-toolchain`. Configure that alias for your build host. Several
helpers hard-code it; `tools/build_pcm4_home.sh` also accepts `PCM4_BUILD_HOST`.
The scripts are examples of the development environment, not an automatically
provisioned CI service.

For a new Linux build workspace, place the checkout at the expected path and
run the toolchain setup there:

```sh
mkdir -p ~/dev/pcm4-qnx-toolchain
git clone https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster.git \
  ~/dev/pcm4-qnx-toolchain/pcm4-project
cd ~/dev/pcm4-qnx-toolchain/pcm4-project
bash tools/setup_qnx_debian.sh
```

For an existing checkout, update/synchronize it instead of cloning over it.

It builds the Docker toolchain from
[luka-dev/qnx65-armv7-toolchain](https://github.com/luka-dev/qnx65-armv7-toolchain)
at the revision pinned in the script. It records the image tag, image ID and
source revision. Docker must already work for the login user or via `sudo -n`.
Cross-compilation does not execute the output on QNX.

## 2. Supply the exact firmware inputs

Keep an unchanged copy of your own unit's files and a hash inventory. For the
existing MU1476 scripts, the important private inputs are:

| Input | Used for |
| --- | --- |
| Stock `dio_manager` and `lsd.sh` | Loader patching, exact originals and rollback |
| `libairplay.so`, target libc and NvSS/display libraries | Hook ABI, symbol/offset review and target import checks |
| Stock `lsd.jxe`, its matching J9 runtime, and converted `pcm4-stock.jar` | HMI class analysis, patching and linkage checks |
| OSGi API and pinned ASM dependencies | Java build/patch tools |
| Compatible runtime M.I.B. SD tree | Menu/scripts base for private SD assembly |

The baseline integration packager expects stock application files under
`private/analysis/mu1476-aio-app50/files/eso/`. The HMI helper expects a prepared
`~/dev/pcm4-qnx-toolchain/hmi-tools/` directory with `pcm4-lsd.jxe`,
`pcm4-stock.jar`, `jxe2jar/` and `deps/`. Follow the input hashes and conversion
notes in [hmi/README.md](../hmi/README.md) and the
[MU1476 Java analysis](research/JAVA_COMPOSITION_MU1476.md).

The scripts deliberately reject unexpected stock classes and binaries. For a
new firmware, identify and validate the new patch sites before defining a new
set of expected hashes. Updating a hash only to bypass a rejection is not a port.

## 3. Run host checks

Run these from the repository root before cross-compiling:

```sh
sh tools/test_pcm4_ready.sh
sh tools/test_pcm4_projection.sh
sh tools/test_pcm4_native.sh
sh tools/test_pcm4_runtime.sh
sh tools/test_controlled_kit.sh
sh wired/installer/tools/test-native.sh
python3 -m unittest discover -s tests -p 'test_pcm4_hmi_reader.py'
```

The runtime suite covers synthetic receive/decode, malformed/partial frames,
reconnect, and the shell supervisor. It needs local socket access. The controlled
kit links shared source/profile files in the checkout; its ZIP packager embeds
their contents so exported kits are self-contained.

`python3 wired/installer/tests/test_complete_install.py` exercises combined install and
restore in an isolated filesystem, but requires the private release/original-file
fixtures named at the top of that test. It is not a clean-checkout-only test.

## 4. Build native target components

From the development checkout, with the remote toolchain configured:

```sh
python3 tools/generate_pcm4_profile.py
bash tools/build_pcm4_home.sh
bash wired/installer/tools/build-native-home.sh
```

The first native build produces the renderer, verifier, baseline hook and target
mock executables. Downloaded outputs are under `private/remote-qnx/`, with
controlled-kit binaries under `controlled-test/bin/`. The second builds the
DB-aware production hook with `PCM4_STAGE6_DB`, downloaded under
`private/releases/stage6-db-build/native/`. Use that DB-aware hook for the
current complete installers, not the baseline hook by accident.

If running directly inside the configured toolchain container with the source
checkout mounted as its working tree, `sh tools/build_pcm4_qnx.sh` is the native
entrypoint. Keep its ARM/softfp flags and linkage choices consistent with the
actual target ABI.

Review the generated ELF reports and run `tools/check_qnx_target.py` against the
unit's actual libc (see its `--help`). The remote helper performs that static
check for the render-test executable when the configured libc is available;
check the other shipped ELF files too. A build PASS does not establish loader,
text-patching, hardware-decoder or live display behavior.

## 5. Build the Java layers in order

The helper scripts run on the Linux host and expect source under
`~/dev/pcm4-qnx-toolchain/pcm4-project/`. Copy the current `hmi/`, `wired/installer/` (as `stage6/`),
`wired/settings-page/` (as `stage7/`) and the helper scripts there first; the host keeps the old folder names. Keep those sources synchronized
with the native checkout.

1. Run `bash tools/build_hmi_debian.sh` on the host. It patches the reviewed
   Porsche display-manager class and builds the base bridge addon. Its latest
   output directory is recorded in `hmi-tools/latest-build.txt`.
2. Copy that output's `pcm4-cluster-addon.jar` to
   `pcm4-project/stage6/stage5-addon.jar` on the host. This historical filename
   means the input/base bridge JAR; it is not an instruction to install Stage5.
3. Run `bash stage6/tools/build-java-home.sh` on the host. It adds the storage
   worker and storage-access patch, runs DB tests, and writes the output path to
   `pcm4-project/stage6/latest-java-build.txt`.
4. Copy its `pcm4-cluster-addon-stage6.jar` to
   `pcm4-project/stage7/stage6-addon.jar` on the host.
5. Run `bash stage7/tools/build-java-home.sh` on the host. It adds the optional
   CAR page seams and tests the helper with widget stubs. The result path is in
   `pcm4-project/stage7/latest-java-build.txt`.
6. Retrieve the renderer and both completed addon JARs into
   `private/releases/complete-build/` as `pcm4-projection-runtime`,
   `pcm4-cluster-addon-stage6.jar` and `pcm4-cluster-addon-stage7.jar`.

For an incremental rebuild that preserves an already-reviewed Stage6 bridge,
run `PCM4_JAVA_BASE=/path/to/stable-stage6.jar bash wired/settings-page/tools/build-all-home.sh`
from the local checkout with the configured `home` SSH alias. This strips only
the replaceable Stage6 storage classes, uploads that explicit base, builds both
Java variants in order and retrieves the outputs. Use a Stage6 JAR, not the
Stage7 variant with its patched screen classes. Compare the retained bridge
classes with the selected stable input before packaging; an old remote base can
silently discard runtime fixes even when compilation passes.

The stock JXE remains intact. The modified classes are supplied in an addon JAR
through the reviewed stock startup/class-loading path. The with-native-UI build
additionally patches `CarScreenFactory` and `ScreenWidget` seams; it does not
launch a separate Java application from GEM.

These desktop JVM tests are valuable but do not prove PCM J9 behavior. The saved
PCM J9 runtime has not successfully started the Java probe in the generic QNX
QEMU guest, so no successful guest Java endurance test is claimed.

## 6. Assemble and verify a private SD package

`wired/installer/tools/package-complete.py` currently consumes:

- `BASE`: the private `pcm4-gem-r11-hybrid-db-test-sd` staging tree, including the
  reviewed startup wrappers, diagnostics, original hashes and menu base.
- `CAND`: the three current renderer/JAR candidates listed above.
- `HOOK`: the freshly compiled DB-aware hook under `private/releases/stage6-db-build/native/`.
- Historical private manifests used to recognize previous project versions for
  full stock restore.

Before rebuilding after native changes, verify `HOOK` points at the newly
built DB-aware hook. Do not assume the packager automatically selects it. Use a
new `REV`/output directory; the script refuses an existing release directory.
Run `python3 wired/installer/tools/package-complete.py` only after those inputs are ready.
It writes the staging tree, ZIP and checksum under `private/releases/`.

On a clean environment, first construct an equivalent baseline from the exact
stock files and compatible runtime M.I.B. tree. The low-level
`tools/package_pcm4_integration.py --help` and `tools/prepare_pcm4_gem.py --help`
expose the earlier integration/menu assembly steps, but they do not bootstrap
all private inputs for the complete packager. Port the baseline manifests and
startup wrappers deliberately; do not substitute a different car's release.

Check both `full/manifest` and `full/SHA256SUMS` payloads, script targets, target
paths, original-file hashes, exported recovery, and archive contents. The
without-UI and with-UI choices must have the intended Java JARs and the same
reviewed native runtime/hook. Re-run install/restore regression fixtures for the
new package, including refusal on unknown edits and corrupt backups.

### Rebuild the regional release cards

`python3 wired/installer/tools/package-v042.py OUTPUT_DIRECTORY` regenerates the three
wired v0.4.2 ZIPs from the archived regional cards under `private/releases/`.
It verifies the inputs and keeps each region's wired payload while applying
the QNX lock cleanup and regenerating checksums. See the
[v0.4.2 wired verification](research/PCM4_V04_WIRED_RELEASE_AUDIT_20261214.md)
for the offline checks and remaining in-car checks.

For a wireless field-test ZIP, use the matching regional Full R2 card with
GEM status and evidence actions, both stock `efs-system.img` variants, and
the QNX ARM daemon built with `--features local-only-without-uplink` after
applying `wireless-us/history/patches/cn-uplink-fallback.patch` in the donor daemon crate.
Perform native target builds on the configured QNX build host. Supply the
channel-parser helper as `--channel-autoconf` when the base card has the
older parser. A current CN base already includes the fix.

```sh
python3 wireless-us/package_saved.py --profile "$profile" --install-only \
  --uplink-daemon "$daemon" "$regional_full_r2_zip" "$efs50" "$efs70" "$output_zip"
python3 wireless-us/gem_gate.py "$output_zip"
```

Use `cn-k0816-mu0815` or `us-mu1476` for `profile` (the ids of this older packager; the wireless region packager uses `mu0815` and `mu1476` from 0.7.5). Follow the
[CN trial notes](CN_MU0815_RUNTIME_TRIAL.md) or
[US trial notes](US_MU1476_RUNTIME_TRIAL.md) for the SD1 workflow. Omit
`--install-only` to stage the saved firewall during **Test Wireless CarPlay**.
See the [CN saved-firewall notes](CN_MU0815_SAVED_FIREWALL.md) or
[US saved-firewall notes](US_MU1476_SAVED_FIREWALL.md) for that workflow. Keep
generated test cards, donor firmware and evidence captures in private storage.

### Build the CN MU0815 Bluetooth pairing trial

The CN HMI uses the PCM add-on and has no Audi `CarPlaySettingsServer` or
`CarPlayBtProfileGuard`. Audi's Rust client receives optional policy and wake
messages on loopback TCP port 19811. The CN trial skips that client while
retaining the Smartphone Integrator policy and native startup gates.

On the QNX build host, use the CN daemon tree with the uplink fallback and the
CN Bluetooth graft build that resolves against the stock MU0815 btstack.
Apply the daemon and graft portions of Audi commit
[`039670b`](https://github.com/luka-dev/mib2q-carplay-rgi/commit/039670bd2ad0410f0cded4497bbec3147302a6cd)
and apply `wireless-us/history/patches/cn-settings-mode.patch` with `git apply -p1` from the
directory containing `daemon/`. Apply Audi commit
[`5de7216`](https://github.com/luka-dev/mib2q-carplay-rgi/commit/5de7216b60e952a8d38e627970c34af9d401e7c2)
with `git apply -p2` from that same directory to remove duplicate iAP2 transport
fields. Run the daemon and `iap2-csm` tests, including the Bluetooth and Wi-Fi
identification checks. Build the ARM daemon and graft and verify the graft
against the stock CN btstack before packing.

```sh
python3 wireless-us/history/refresh_qnx_shell.py --cn-pairing-retry "$daemon" "$btstack" \
  "$cn_native_pf_order_zip" "$output_zip"
```

The donor retries a new-peer probe only after an eligible peer or a probe
event reaches the daemon. This card leaves the PCM HMI in place. A fresh
pairing initiated from the iPhone tests the Bluetooth advertisement and
incoming CarPlay RFCOMM path. Collect evidence before Reset, including
whether the iPhone offered CarPlay.

For the CN callback trial, build the add-ons on the build host with
`wireless-us/hmi/PatchBluetooth.java`, the exact CN stock JAR, and both
current wired add-ons. Compile `Pcm4acBluetoothProbe.java` for the Java 1.4 target
and run `Pcm4acBluetoothProbeTest` against both outputs. Apply
`wireless-us/history/patches/cn-admission-retry.patch` and
`wireless-us/history/patches/cn-graft-diagnostics.patch` from the respective build
directories containing `daemon/` and `graft/`. Pass the rebuilt daemon
and btstack to `--cn-pairing-retry`, adding
`--cn-hmi-callback "$stage6_jar" "$stage7_jar"` to the command above.
Install one of the wired options from the new card before starting the
wireless trial so the PCM loads the updated callback on reboot.

Apply `wireless-us/history/patches/cn-cleanup-recovery.patch` after the admission patch
for the CN cleanup trial. Run the `cn_reconnect_phone_test` daemon tests
on the build host. A simulated iPhone negotiates iAP2 through the bridge,
authenticates with an MFi test provider, requests the Wi-Fi configuration
and reconnects while a mock receiver reports native cleanup. The tests
check that the new link receives one receiver-bound StartSession if
cleanup clears, and that its offer is dropped after 12 seconds of
pending cleanup. The fixture ends at StartSession. Onboard Wi-Fi and
AirPlay still need a car test.

## 7. What must change for another car?

Create a separate profile/target definition and preserve the working MU1476
baseline. Use the [research index](README.md) for the firmware evidence behind
this implementation.

| Concern | What to establish on the new target | Relevant starting points |
| --- | --- | --- |
| Platform and cluster link | CPU/OS ABI, graphics stack and actual physical video transport; an NvSS/LVDS path is not interchangeable with another transport | `native/pcm4_nv_binding.*`, output/context research |
| Native firmware | Exact receiver/crypto APIs, symbol provenance, ARM instruction preconditions and loader seam | `native/pcm4_identity.*`, `native/pcm4_airplay_hook.c`, `tools/prepare_pcm4_loader.py` |
| Cluster destination | Correct output, layer/displayable, geometry, priority and stock ownership behavior | Profile JSON, `native/pcm4_mu1476_display.*` |
| HMI takeover | Brand-specific display manager, navigation contexts, declaration acknowledgement and restoration of current stock requests | `hmi/tools/PatchPorsche.java`, `ProjectionBridge.java` |
| Phone advertisement | Auxiliary descriptor, UUID, stream111 negotiation, accepted port/path and feature URLs | `native/pcm4_airplay_hook.c`, `native/pcm4_command.h` |
| Layout | Real visible aperture, pixel canvas, physical millimetres, speed/ETA/turn UI and stock overlays | Profile JSON and [safe-area guide](../wired/installer/SAFE_AREA.md) |
| Persistent settings | Actual storage interface, namespace/key ownership and flush/readback semantics | `wired/installer/java/local/pcm4/Stage6Settings.java`, `wired/installer/tools/PatchStage6.java` |
| Native settings UI | Actual CAR screen factory, widgets, focus/Back handling and lifecycle | `wired/settings-page/tools/PatchStage7.java`, `wired/settings-page/java/local/pcm4/Stage7Page.java` |
| Deployment/recovery | Startup scripts, filesystem mounts, boot ordering, originals, manifests and self-contained recovery | `integration/`, `wired/installer/complete.sh`, package builders |

Current storage uses namespace `20547`, profile key `1295253505` and probe key
`1295253506`, with tagged values. Those are a project convention, not a universal
OEM reservation. Check for collisions and adapt both readers/writers together.

Context900, displayable60, output0, localhost port19820, 448 × 448 pixels and
121 × 121 mm are this target's selected values. They are not defaults for other
cars. Profile generation changes some constants; hook offsets, Java patch
hashes, class names and installer originals require independent work.

For a different firmware, re-derive all patch/identity guards from its files,
inspect imports against its libraries, validate an isolated pattern and stock
restore, then check phone negotiation, reconnect, startup and sustained video.
Test the optional native UI last so widget integration is distinguishable from
video takeover. Review an uninterrupted run longer than the previous failure
interval and record any phone/owner restarts. Do not claim a working port from
compilation or one successful menu action alone.

## Upstream references

- [Audi MHI2 auxiliary-screen reference](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto): architectural comparison, not a drop-in Porsche installer.
- [QNX ARMv7 build toolchain](https://github.com/luka-dev/qnx65-armv7-toolchain): use the revision pinned by the setup script.
- [M.I.B. framework](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash): compatible launcher/menu setup.
- [Porsche US POG11 MU1476 AIO](https://github.com/harman-f/MHI2_US_POG11_K5186_1-MU1476-AIO): firmware context and its own compatibility constraints.
