# Porsche PCM4 Wireless CarPlay and Cluster Projection

[![Latest release](https://img.shields.io/github/v/release/CorsairCat/mhi2-pcm4-carplay-alt-cluster?sort=date&label=latest%20release)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/latest)
[![Latest pre-release](https://img.shields.io/github/v/release/CorsairCat/mhi2-pcm4-carplay-alt-cluster?include_prereleases&sort=date&label=pre-release&color=orange)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases)
[![Total release downloads](https://img.shields.io/github/downloads/CorsairCat/mhi2-pcm4-carplay-alt-cluster/total?label=release%20downloads)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases)

Wireless CarPlay and a CarPlay map in the instrument cluster for Porsche PCM4: Macan, 718, Cayenne, 911.
Firmware not supported? Export it with the export tool and upload it to [Issues](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/issues): see the [step-by-step guide below](#firmware-not-listed).

> [!CAUTION]
> **CarPlay enabled by a patched `smartphone_integrator`? Read this first.**
> Some cars, mostly CN, had CarPlay switched on by a third-party tool that modifies the PCM's `smartphone_integrator` executable to force every feature code (FEC) on, instead of proper M.I.B. FEC coding.
> - This project does not support that patch. Wireless CarPlay runs our own service built from the stock file, so a car whose CarPlay only works because of the patch may have wireless CarPlay refused.
> - The one known patched file on CN P1502 installs with a warning; any other modified file is refused and nothing is changed.
> - Before installing, enable CarPlay properly with M.I.B. + FEC coding (GEM > m.i.b. > add FECs / CP/AA coding; [guide](https://stormeye818.github.io/porsche-carplay-tool/)) and restore the stock `smartphone_integrator`.

## Contents

- [Features](#features)
- [Supported firmware](#supported-firmware)
- [Download](#download)
- [Install](#install)
- [Restore and troubleshooting](#restore-and-troubleshooting)
- [Firmware not listed?](#firmware-not-listed)
- [How it works](#how-it-works)
- [For developers](#for-developers)
- [References and acknowledgements](#references-and-acknowledgements)
- [License](#license)

## Features

- **Wireless CarPlay** (v0.7.7, test version):
  - uses the PCM's own Wi‑Fi and Bluetooth;
  - new iPhones pair through the voice key or the settings page; the car dials known phones automatically;
  - track info and Siri work over wireless;
  - sends the car's GPS position to the iPhone over the Wi‑Fi CarPlay link (from 0.7.8; 0.7.7 offered it on Bluetooth, where current iPhones' requests were lost, so Maps used the phone's own GPS). An iPhone that never opens the Wi‑Fi link gets it over Bluetooth from its second connection;
  - sends the car's speed, acceleration and yaw rate to the iPhone, so CarPlay Maps keeps your position in tunnels and car parks where GPS drops out. Acceleration and yaw start after the car calibrates them during a short drive; switch them off with **Motion data** on the CarPlay settings page.
- **Cluster map:** the iPhone draws a separate CarPlay navigation view for the instrument cluster. It is not a mirror of the center screen.
- **CarPlay settings page** in CAR > CarPlay settings. It controls:
  - the cluster map on or off;
  - map, instructions or both;
  - the cluster layout (Standard, or Cayenne 958 for 958.2 retrofits; from 0.7.7 the iPhone draws the 958 map at 480×512 and the PCM scales it down, so apps look sharp);
  - turn hints, speed limit and arrival time.

  The last row shows the installed version and whether it is the wired or the wireless build.

  It follows the PCM language: English, German, French, Italian, Spanish, Chinese and Japanese.
- **Safe install:**
  - every action checks the PCM's firmware files first, and refuses and changes nothing on any mismatch;
  - Restore stock puts back every original file.

<p align="center">
  <img src="docs/images/cluster-navigation-demo.jpg" alt="CarPlay map on the center display and in the instrument cluster" width="49%">
  <img src="docs/images/carplay-settings-entry-demo.jpg" alt="CarPlay settings page in CAR settings" width="49%">
</p>
<p align="center"><sub>Left: CarPlay map in the instrument cluster. Right: the CarPlay settings page.</sub></p>

## Supported firmware

| Region | PCM4 firmware | Wireless v0.7.7 | Wired v0.4.7 |
| --- | --- | --- | --- |
| CN | `MHI2_CN_POG11_K0816` / MU0815 | Yes | Yes |
| CN | `MHI2_CN_POG11_P1101` / MU1101 | Yes (not car-tested) | — |
| CN | `MHI2_CN_POG11_P1502` / MU1502 | Yes | — |
| EU | `MHI2_ER_POG11_K5126_1` / MU1394 | Yes (not car-tested) | Yes |
| JP | `MHI2_JP_POG11_P0816` / MU0816 | Yes | — |
| US | `MHI2_US_POG11_K5186_1` / MU1476 | Yes | Yes |

- **Not sure which firmware you have?** Every card checks the PCM's firmware before it changes anything, so a card for the wrong firmware just refuses.
- **Other regions with the same MU** may work with the matching card, but untested and **at your own risk**. On any mismatch the card refuses and changes nothing.
- **Firmware not in the table?** Follow the [export guide](#firmware-not-listed) to send it for porting.

## Download

### Wireless v0.7.7 (test version)

> [!WARNING]
> **v0.7.7 is still a test version. Use it with caution.**
> - It changes system files on the PCM.
> - CN P1101 (MU1101) and EU (MU1394) have never been tested in a car.
> - Make sure you can open the GEM and know how to restore stock before installing.
> - For the stable version, use wired v0.4.7.

[Download v0.7.7][wireless-release]: one universal SD card that picks the matching firmware profile by itself. The release has `INSTALL.html`, a log card and a restore card.

**Known issues**
- **CN cars with modified firmware:** a CN P1502 whose `smartphone_integrator` carries the known third-party FEC patch installs with a warning, but wireless CarPlay may be refused if CarPlay depends on that patch. Code CarPlay with M.I.B. + FEC instead and restore the stock file. Any other modified file is refused and nothing is changed.
- **CN wireless:** a session can drop a few minutes in after the iPhone's Bluetooth link drops; a cable connection brings it back. Cause still open.
- **CN P1502:** start-up can hang at the logo with wireless installed. Cause still open; Restore stock returns the car to stock.
- **Black start-up screen:** in rare cases the start-up screen stays blank while the camera and CarPlay still work (seen on CN MU0815). A fix is included for every firmware version but not yet tested in a car.
- **JP MU0816 (one report):** wireless CarPlay sometimes shows up on the iPhone but doesn't connect, and iPhone settings shows the car under another car's name. Under investigation; logs from the log card help.
- **Cluster:** switching back to map plus directions during a drive doesn't work yet.
- **Not tested:** a wired and a wireless phone at the same time.

### Wired v0.4.7 (stable)

| Region | Firmware | SD card |
| --- | --- | --- |
| CN | `MHI2_CN_POG11_K0816` / MU0815 | [CN wired Alt Screen ZIP][cn-wired] |
| EU | `MHI2_ER_POG11_K5126_1` / MU1394 | [EU wired Alt Screen ZIP][eu-wired] |
| US | `MHI2_US_POG11_K5186_1` / MU1476 | [US wired Alt Screen ZIP][us-wired] |

[v0.4.7 SHA-256 checksums][wired-checksums] · [All releases][latest-release]

## Install

You need the M.I.B. Green Engineering Menu (GEM); see [M.I.B.](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash). Keep the engine running or a charger connected during every action. The card installs files through the GEM; it is not a firmware update.

### Wireless

1. Turn on the car's Wi‑Fi: **PHONE** → **OPT** → **Set phone** → **Wi‑Fi settings**.
2. Extract the universal card to SD1. In GEM, run **PCM4_CarPlay_Advanced → Check firmware profile**. The first line must name your firmware.
3. Follow `INSTALL.html` from the release.

### Wired

1. Check the ZIP against the checksums. Extract it to the root of a FAT32 SD card and insert it in **SD1**.
2. In GEM, open **PCM4_CN_Wired_CarPlay**, **PCM4_EU_Wired_CarPlay** or **PCM4_US_Wired_CarPlay**.
3. Run **Back up CarPlay recovery files** and keep a copy of `pcm4-tests/backups/`.
4. Select **Install Wired CarPlay + Alt Screen** (or **Install Alt Screen without CAR page** for GEM controls only) and wait for **PASS**.
5. Fully restart the PCM and connect the iPhone by USB.

Upgrading from an earlier v0.4.x keeps your settings: install over it. Full instructions: [Install through M.I.B.](docs/INSTALL_WITH_MIB.md).

## Restore and troubleshooting

- **Wireless:** **Restore stock** in the GEM, or, without the GEM, the restore card from the release.
- **Wired:** **Restore Stock CarPlay Files**, wait for **PASS**, then fully restart the PCM.
- **REFUSED:** nothing was changed, and the message says why (usually the firmware doesn't match).
- **Wireless problems:** run **Collect logs** in the same drive, or use the log card for start-up problems. Attach the `pcm4ac-kit/logs/` folder (wireless) or `pcm4-tests/logs/` (wired) to an issue. The logs contain no phone or car identifiers.

## Firmware not listed?

Use the read-only export card
[`pcm4-export-porting-tool-v0.4.2-sd.zip`][export-tool] (attached to the v0.4.2 and v0.4.7 releases). It copies the files a
port needs from a running PCM4 to SD1 and changes nothing on the unit.

1. Extract the ZIP to the root of a **separate** FAT32 SD card with at least
   400 MB free, and insert it in SD1.
2. In GEM, open **PCM4 Firmware Export** and select **Export firmware files to SD1**.
   Keep the engine running or the car on a charger; the export takes several minutes.
3. Wait for `Export complete` (or `Export incomplete`; that folder is still useful),
   then leave GEM and remove the card.
4. Zip the whole new folder under `pcm4-firmware/exports/` and open an issue
   with the car model, year and the train/MU from `version.txt`.

The export leaves out pairings, unit serials, the VIN, keys and certificates, but
it contains OEM firmware. Don't attach it unencrypted to a public issue. Encrypt
it to the project's [age](https://github.com/FiloSottile/age) public key, so
only the maintainer can open it:

```text
age16kygjjhks56jke6fu76x4vump3hzlfu28yvg5z4lqh78epfpyqts3vrg8c
```

```sh
age -r age16kygjjhks56jke6fu76x4vump3hzlfu28yvg5z4lqh78epfpyqts3vrg8c \
    -o pcm4-export.zip.age pcm4-export.zip
```

The encrypted file is usually too large to attach to an issue. Upload it to a
file-sharing service and post the link in the issue.

## How it works

```text
iPhone navigation app
  -> stock CarPlay session with an advertised auxiliary display
  -> encrypted type 111 H.264 stream
  -> PCM session hooks and stock AES derivation/CTR
  -> plaintext Screen messages over localhost
  -> separate NvSS renderer / displayable 60
  -> existing cluster display route

Decoded-frame readiness -> Java hand-over -> context 900 = [60]
Disconnect / stale readiness / disable -> restore latest stock HMI request
```

The receiver hook extends `/info` with an auxiliary display descriptor, adds the
listening port to the stream 111 SETUP response, and requests navigation through
`showUI` with that display's UUID. Stock functions establish the session and
supply key derivation and decryption; keys stay inside the hooked process.

`showUI` asks the phone to choose the auxiliary content; it does not create a
PCM composition context. The Java bridge declares context 900 = [60] and selects
it for the terminal 1 navigation contexts 72–77 while readiness is fresh. Unlike
the stock context 74 = [22,33], it does not combine the stock intersection and
map displayables. Requests for other pages pass through.

Cluster video: 448×448 at up to 30 fps, default safe area 240×360 at (104,44), advertised as 110×110 mm. Cayenne 958 (from wireless 0.7.7): 480×512 requested from the iPhone, safe area 256×412 at (112,50), scaled by half in hardware into the 958 cluster window at 0,0 240×256. Native turn arrows and speed-limit fields need a separate Porsche guidance data path and are follow-on work.

## For developers

| Guide | Use it for |
| --- | --- |
| [Build and adapt to other cars](docs/BUILD_AND_PORT.md) | Native and Java builds, firmware inputs, packaging and porting |
| [Region porting](docs/REGION_PORTING.md) | How the wireless stack is built per firmware profile |
| [Documentation index](docs/README.md) | Guides and dated engineering notes |
| [MU1476 engineering record](docs/research/PCM4_MU1476_DISPLAY_PORT.md) | Current status of the display port |

| Directory | Contents |
| --- | --- |
| `native/` | Receiver hooks, crypto adapter, ARM guards, renderer and readiness protocol |
| `hmi/` | Porsche Java hand-over bridge, class patcher and tests |
| `profiles/` | MU1476 development profile |
| `wired/installer/` | Wired install/restore, preferences, GEM options, safe-area configuration and wired card packers (was `stage6/`) |
| `wired/settings-page/` | CAR > CarPlay settings page (was `stage7/`) |
| `wireless-us/` | Wireless test-card scripts, packagers, build patches and host checks |
| `controlled-test/`, `integration/` | Earlier test kit and low-level installer |
| `tests/` | Host fixtures and isolated integration tests |
| `tools/` | Analysis, profile generation, build and packaging helpers |
| `docs/` | Guides, dated engineering notes and firmware findings |

Host-side checks:

```sh
python3 tools/generate_pcm4_profile.py
sh tools/test_pcm4_projection.sh
sh tools/test_pcm4_runtime.sh
sh tools/test_controlled_kit.sh
sh wired/installer/tools/test-native.sh
```

The runtime tests use localhost sockets and synthetic graphics functions. Target
builds need a QNX ARM toolchain (macOS Clang does not provide the QNX runtime)
and firmware inputs that are not in this repository; see
[Build and adapt to other cars](docs/BUILD_AND_PORT.md) and `hmi/README.md`.
Firmware, extracted libraries, converted OEM classes and vehicle evidence are
never committed.

## References and acknowledgements

These projects informed the work. Their supported firmware, output paths and
feature claims are separate from this Porsche port.

| Reference | Contribution |
| --- | --- |
| [aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto) | Primary architectural reference: auxiliary receiver, Tegra graphics, heartbeat-based HMI hand-over and loader integration |
| [luka-dev/mib2q-carplay-rgi](https://github.com/luka-dev/mib2q-carplay-rgi) | Auxiliary stream and route guidance on Audi MHI2Q |
| [harman-f/mhi2_altscreen_carplay](https://github.com/harman-f/mhi2_altscreen_carplay) | Auxiliary video protocol and an alternative MOST transport |
| [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) | Porsche cluster projection and guidance on a different platform |
| [chefranov/mhi2-au37x-carplay](https://github.com/chefranov/mhi2-au37x-carplay) | Additional Audi MHI2 implementation |
| [harman-f/MHI2_US_POG11_K5186_1-MU1476-AIO](https://github.com/harman-f/MHI2_US_POG11_K5186_1-MU1476-AIO) | Background on the MU1476 firmware reference |
| [Mr-MIBonk/M.I.B._More-Incredible-Bash](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash) | SD launcher and GEM script framework |

The reviewed Audi receiver is pinned in the
[session-hook analysis](docs/research/IPHONE_SESSION_HOOKS_MU1476.md) to
[commit d5b51417185fa0afefe726fa2df82815693723fd](https://github.com/aberbic/Audi-MHI2-Virtual-Cockpit-Altscreen-CarPlay-AndroidAuto/blob/d5b51417185fa0afefe726fa2df82815693723fd/carplay/src/native/libaltscreen111_mu1438.c).
That implementation captures the session master key through a caller-checked
CBC hook; this port hooks the stock session-security setter directly and binds
the key to the session. Both use the auxiliary connection ID and the stock
screen key derivation and CTR functions.

This project is independent of Porsche, Audi, Volkswagen, Apple and Harman.
Referenced projects keep their own licenses and attribution terms.

## License

Project code is licensed under the **GNU General Public License, version 3 only
(SPDX: GPL-3.0-only)**; see [LICENSE](LICENSE). Copyright 2026 the project
contributors. See [NOTICE.md](NOTICE.md) for upstream references and
attribution. Third-party notices and licenses still apply. This license grants
no rights to Porsche, Harman, Apple or QNX firmware, libraries or OEM classes.

[latest-release]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/latest
[cn-wired]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.7/pcm4-cn-k0816-mu0815-wired-alt-screen-v0.4.7-sd.zip
[eu-wired]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.7/pcm4-eu-k5126-mu1394-wired-alt-screen-v0.4.7-sd.zip
[us-wired]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.7/pcm4-us-mu1476-wired-alt-screen-v0.4.7-sd.zip
[wired-checksums]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.7/SHA256SUMS.txt
[wireless-release]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/tag/v0.7.7
[export-tool]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.2/pcm4-export-porting-tool-v0.4.2-sd.zip
