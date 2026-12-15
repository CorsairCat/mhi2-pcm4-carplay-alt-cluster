# Porsche PCM4 CarPlay Cluster Projection

[![Latest release](https://img.shields.io/github/v/release/CorsairCat/mhi2-pcm4-carplay-alt-cluster?sort=date&label=latest%20release)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/latest)
[![Total release downloads](https://img.shields.io/github/downloads/CorsairCat/mhi2-pcm4-carplay-alt-cluster/total?label=release%20downloads)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases)

A development project to bring a separate, iPhone-generated CarPlay navigation
view to the instrument cluster of a Porsche Macan with PCM4/MHI2, while keeping
the main PCM CarPlay display usable.

The project adapts the auxiliary-display approach explored by Audi MHI2 and
related projects to Porsche-specific firmware, graphics routing and HMI logic.
It uses wired CarPlay and the existing navigation display connection. It requests
an additional presentation from the phone rather than mirroring the center screen.

## Download wired v0.4.2

Choose the ZIP that matches the PCM firmware train and MU. These are experimental
SD installers. The region checks, backup, install, and restore paths passed
offline. USB projection and screen rendering on each vehicle remain field checks.

| Region | PCM4 firmware | SD package |
| --- | --- | --- |
| CN | `MHI2_CN_POG11_K0816` / MU0815 | [CN wired Alt Screen ZIP][cn-wired] |
| EU | `MHI2_ER_POG11_K5126_1` / MU1394 | [EU wired Alt Screen ZIP][eu-wired] |
| US | `MHI2_US_POG11_K5186_1` / MU1476 | [US wired Alt Screen ZIP][us-wired] |

[Latest GitHub release][latest-release] · [v0.4.2 SHA-256 checksums][wired-checksums] · [Wired release verification](docs/research/PCM4_V04_WIRED_RELEASE_AUDIT_20261214.md)

### Prepare and install from SD1

1. Confirm you can open the M.I.B. Green Engineering Menu (GEM) before preparing this card.
2. Verify the ZIP checksum. Extract its contents directly to a writable FAT32 SD card root, then insert it in SD1.
3. Open **PCM4_CN_Wired_CarPlay**, **PCM4_EU_Wired_CarPlay**, or **PCM4_US_Wired_CarPlay** in GEM. Run **Back up CarPlay recovery files** and keep a copy of `pcm4-tests/backups/`.
4. Select **Install Wired CarPlay + Alt Screen** for the CAR settings page, or **Install Alt Screen without CAR page** for GEM controls. Wait for **PASS**, fully restart PCM, and reconnect the iPhone by USB.
5. To undo the installation, select **Restore Stock CarPlay Files**, wait for **PASS**, and fully restart PCM.

Use this card through GEM. The ZIP installs application files on the matching
firmware. Firmware flashing and M.I.B. setup use their own update media and
procedures. If an older installer left a lock, fully restart PCM before using
v0.4.2. [Full SD setup and recovery instructions](docs/INSTALL_WITH_MIB.md)

### Wireless field-test builds

CN MU0815 and US MU1476 have separate Full R2 test builds with a one-boot
trial, an immediate local-only discovery path when the PCM reports no uplink,
and saved firewall profiles after a successful trial. iPhone pairing, the
first installed reboot, and USB handoff still need vehicle verification.
The public v0.4.2 release contains the wired cards. [CN trial notes](docs/CN_MU0815_RUNTIME_TRIAL.md) · [US trial notes](docs/US_MU1476_RUNTIME_TRIAL.md)

[latest-release]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/latest
[cn-wired]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.2/pcm4-cn-k0816-mu0815-wired-alt-screen-v0.4.2-sd.zip
[eu-wired]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.2/pcm4-eu-k5126-mu1394-wired-alt-screen-v0.4.2-sd.zip
[us-wired]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.2/pcm4-us-mu1476-wired-alt-screen-v0.4.2-sd.zip
[wired-checksums]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.2/SHA256SUMS.txt

## Vehicle demos

Owner-supplied photos from the development vehicle, before the r16/r17 settings-page
and text-size updates. They demonstrate cluster navigation and the CAR menu entry;
they do not verify the current settings subpage or the 110 mm scaling trial.

![CarPlay navigation on the PCM4 main display and instrument cluster](docs/images/cluster-navigation-demo.jpg)

*Separate navigation views on the center display and cluster, using the tall cluster layout.*

![CarPlay settings entry added to the stock PCM CAR vehicle settings](docs/images/carplay-settings-entry-demo.jpg)

*CarPlay settings entry in the stock CAR menu. The updated full-width subpage is not pictured.*

## Installation and development guides

| Guide or upstream project | Use it for |
| --- | --- |
| [Install through M.I.B.](docs/INSTALL_WITH_MIB.md) | Prepare the runtime SD, choose an installer, restart, configure, collect logs and restore stock |
| [Build and adapt to other cars](docs/BUILD_AND_PORT.md) | Set up native/Java builds, supply private firmware inputs, assemble packages and review firmware-specific porting changes |
| [Porsche US POG11 MU1476 AIO firmware](https://github.com/harman-f/MHI2_US_POG11_K5186_1-MU1476-AIO) | Firmware background and that project's supported-train/install instructions |
| [M.I.B. — More Incredible Bash](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash) | Upstream SD launcher, GEM scripts and M.I.B. setup instructions |

## Target and scope

| Item | Development baseline |
| --- | --- |
| Vehicle | 2017 Porsche Macan, PCM4/MHI2 |
| Original owner-reported firmware | `MHI2_US_POG11_P3300`, MU0809, hardware051 |
| Inspected development reference | `MHI2_US_POG11_K5186_1`, MU1476, supplied AIO reference |
| Release compatibility | CN MU0815, EU MU1394 and US MU1476 with matching component identities |
| Connection | USB in v0.4.2; experimental wireless builds for CN and US |
| Candidate video profile | 448×448, up to 30 fps; fresh-install safe area 240×360 at (104,44); 110×110 mm advertised size |
| Candidate graphics/HMI route | NvSS output0, logical displayable60, terminal1, context900=[60] |

Output0 follows a conditional offline boot/driver trace. Displayable60 and
context900 are selected development values; active attachment, registration,
geometry and visibility must be checked on the car. Analysis of the AIO reference
is not a recommendation to install that firmware package.

The first goal is auxiliary map video with automatic navigation-page handover
and restoration of the latest stock request. Native turn arrows and speed-limit
fields are preferred follow-on work. They require a separate Porsche guidance
data path. The released cluster view displays the auxiliary presentation
rendered by the iPhone.

## How it works

```text
iPhone navigation app
  -> stock CarPlay session with an advertised auxiliary display
  -> encrypted type111 H.264 stream
  -> PCM session hooks and stock AES derivation/CTR
  -> plaintext Screen messages over localhost
  -> separate NvSS renderer / displayable60
  -> existing cluster display route, subject to vehicle validation

Decoded-frame readiness -> Java handover -> context900=[60]
Disconnect / stale readiness / disable -> restore latest stock HMI request
```

The receiver hook extends `/info` with an auxiliary display descriptor, adds the
listening port to a stream111 SETUP response, and requests navigation through
`showUI` using that display's UUID. Stock functions establish the session and
supply key derivation and decryption. Keys stay inside the hooked process.

`showUI` asks the phone to select auxiliary content. It does not create a PCM
composition context. The Java bridge separately declares900=[60] and selects it
for terminal1 navigation contexts72–77 while readiness is fresh. Unlike stock
context74=[22,33], this projection context does not combine the stock intersection
and map displayables. Other-page requests pass through.

## Start here

Use the [complete install guide](stage6/COMPLETE_INSTALL.md) for the current
combined install/enable actions and full project rollback. Both installation
choices work from stock or a recognized previous project installation; neither
requires running the older staged tests first. Restart PCM after a successful
install or stock restore.

The [documentation index](docs/README.md) separates current operation from
historical firmware analysis. [PRERELEASE.md](PRERELEASE.md), the older
[controlled test guide](controlled-test/ONBOARDING_TEST_GUIDE.md), and the
[GEM stage guide](gem/README.md) retain the earlier development workflows for
reference. They do not describe the current SD menu.

- [Requirements and research](docs/research/PCM4_CARPLAY_CLUSTER_RESEARCH.md): owner baseline,
  scope, preferred features and source history.
- [Audi versus Porsche comparison](docs/research/AUDI_PCM4_METHOD_COMPARISON.md): architectural
  references and why their existing installers are not interchangeable.
- [MU1476 engineering record](docs/research/PCM4_MU1476_DISPLAY_PORT.md): current implementation,
  firmware findings, verification and remaining vehicle gates.
- [Controlled test kit](controlled-test/README.md): Stage0–2 collection, synthetic
  tests and bounded pattern rendering.
- [Integration procedure](integration/README.md): disabled installation, loading,
  enablement and guarded rollback.
- [Session hooks](docs/research/IPHONE_SESSION_HOOKS_MU1476.md),
  [Java composition](docs/research/JAVA_COMPOSITION_MU1476.md) and
  [output/context trace](docs/research/NVSS_OUTPUT_CONTEXT_TRACE_MU1476.md): supporting analysis.

Some research sections describe earlier states of the investigation. Use the
implementation follow-ups and latest engineering record for current status.

## Source and build layout

| Directory | Contents |
| --- | --- |
| `native/` | Receiver hooks, crypto adapter, ARM guards, renderer and readiness protocol |
| `hmi/` | Porsche Java handover bridge, class patcher and tests |
| `profiles/` | Canonical MU1476 development profile |
| `controlled-test/` | Standalone test kit, evidence collector and onboarding guide |
| `integration/` | Installer, explicit controls, rollback and operating instructions |
| `stage6/` | Complete install/restore, persistent preferences, GEM options and safe-area configuration |
| `stage7/` | Optional PCM CAR settings page and Java UI integration |
| `wireless-us/` | CN and US test-card scripts, packagers, build patches and host checks |
| `tests/` | Host fixtures and isolated integration tests |
| `tools/` | Analysis, profile generation, build and packaging helpers |
| `docs/research/` | Dated engineering notes, firmware findings and Audi comparisons |
| `private/` | Ignored local firmware, derived artifacts, evidence and packages; see below |

Host-side checks and profile generation:

```sh
python3 tools/generate_pcm4_profile.py
sh tools/test_pcm4_projection.sh
sh tools/test_pcm4_runtime.sh
sh tools/test_controlled_kit.sh
sh stage6/tools/test-native.sh
```

The [safe-area guide](stage6/SAFE_AREA.md) documents the optional 240×360 preset
at(104,44), custom calibration and application on the next CarPlay connection.
Stage6 installer tests require the private Stage5 baseline fixture; Java/target
builds also require the documented owner-supplied firmware/toolchain inputs.

The runtime tests use localhost sockets and synthetic graphics functions.
Native target builds require a QNX ARM toolchain; ordinary macOS Clang/Homebrew
compilers do not supply the QNX runtime. `tools/build_pcm4_home.sh` uses the
owner's configured SSH/Docker workspace. The Java build helper likewise expects
private, hash-pinned inputs on that workspace. These are environment-specific
helpers, not a clean-checkout toolchain installer; see the engineering record
and `hmi/README.md` for the setup and inputs.

Generated private archives contain the compiled test components; source checkout
alone does not include ignored binaries or firmware inputs. The current combined installer installs application files and enables automatic
startup for the next PCM boot; it is not a firmware-update bundle. The earlier
low-level integration installer remains available for development.

## References and acknowledgements

These projects informed the investigation. Their supported firmware, output
paths and feature claims are distinct from this Porsche port.

| Reference | Contribution to this investigation |
| --- | --- |
| [aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto) | Primary architectural reference: auxiliary receiver, Tegra graphics, heartbeat-based HMI handover and loader integration |
| [luka-dev/mib2q-carplay-rgi](https://github.com/luka-dev/mib2q-carplay-rgi) | Related auxiliary-stream and route-guidance investigation on Audi MHI2Q |
| [harman-f/mhi2_altscreen_carplay](https://github.com/harman-f/mhi2_altscreen_carplay) | Auxiliary video protocol and an alternative MOST transport implementation |
| [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) | Related Porsche cluster projection and guidance work on a different platform |
| [chefranov/mhi2-au37x-carplay](https://github.com/chefranov/mhi2-au37x-carplay) | Additional Audi MHI2 implementation reference |
| [harman-f/MHI2_US_POG11_K5186_1-MU1476-AIO](https://github.com/harman-f/MHI2_US_POG11_K5186_1-MU1476-AIO) | Background for the supplied Porsche firmware reference |
| [Mr-MIBonk/M.I.B._More-Incredible-Bash](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash) | Runtime SD launcher and GEM script framework |

The reviewed Audi receiver is pinned in the
[session-hook analysis](docs/research/IPHONE_SESSION_HOOKS_MU1476.md) to
[commit d5b51417185fa0afefe726fa2df82815693723fd](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/d5b51417185fa0afefe726fa2df82815693723fd/carplay/src/native/libaltscreen111_mu1438.c).
That implementation captures the session master key through a caller-checked
CBC hook; this port hooks the stock session-security setter directly and binds
the key to the session. Both use the auxiliary connection ID and stock screen
key derivation/CTR functions. The Porsche route, profile and Java patch are
reviewed separately against the supplied firmware.

Firmware, extracted libraries, converted OEM classes, proprietary-derived
integration archives and vehicle evidence belong in ignored private storage,
not Git. Referenced projects retain their own licenses and attribution terms.
This project is independent of Porsche, Audi, Volkswagen, Apple and Harman.

## License

Project code is licensed under the **GNU General Public License, version3 only
(SPDX: GPL-3.0-only)**; see [LICENSE](LICENSE). Copyright2026 the project
contributors. See [NOTICE.md](NOTICE.md) for upstream references and attribution.
Existing third-party notices and licenses remain applicable. This license does
not grant rights to Porsche/Harman/Apple/QNX firmware, libraries or OEM classes.

## Local workspace storage

| Path (ignored by Git) | Contents |
| --- | --- |
| `private/releases/current/` | Current SD snapshot ZIP and checksum |
| `private/releases/` | Build candidates and release staging trees |
| `private/archive/root-bundles/` | Preserved older SD trees, ZIPs and validation reports |
| `private/firmware/original-inputs/` | Original supplied firmware archives and patch tree |
| `private/reference/layout/` | Owner photographs and generated safe-area drawings |
| `private/analysis/` | Firmware extraction, offline probes and QNX/QEMU results |
| `private/vehicle-diagnostics/` | Captured run evidence |
| `private/backups/` | Preserved SD contents, logs and recovery copies |

The cleanup move inventory is stored locally under `private/workspace-cleanup/`.
The SD card and compiled payload behavior are unchanged by this reorganization.
