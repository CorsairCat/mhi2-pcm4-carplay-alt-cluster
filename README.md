# Porsche PCM4 CarPlay Cluster Projection

[![Latest release](https://img.shields.io/github/v/release/CorsairCat/mhi2-pcm4-carplay-alt-cluster?sort=date&label=latest%20release)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/latest)
[![Latest pre-release](https://img.shields.io/github/v/release/CorsairCat/mhi2-pcm4-carplay-alt-cluster?include_prereleases&sort=date&label=pre-release&color=orange)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases)
[![Total release downloads](https://img.shields.io/github/downloads/CorsairCat/mhi2-pcm4-carplay-alt-cluster/total?label=release%20downloads)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases)

Wireless CarPlay and a CarPlay map in the instrument cluster for Porsche PCM4: Macan, 718, Cayenne, 911.
Firmware not supported? Run the [export tool](#firmware-not-listed-export-it-for-porting) and upload it to [Issues](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/issues).

Shows a separate CarPlay navigation view, drawn by the iPhone, on the
instrument cluster of a Porsche with PCM4 (Harman MHI2), while the center
display keeps its own CarPlay screen.

The project adapts the auxiliary-display ("Alt Screen") approach from the Audi
MHI2 projects to Porsche firmware, graphics routing and HMI logic. It requests
an additional presentation from the phone; it does not mirror the center screen.

## Wireless CarPlay v0.6.15-alpha (test version)

> [!WARNING]
> **v0.6.15-alpha is a test pre-release. Use it with caution.**
> - It changes system files on the PCM.
> - Two of its four firmware profiles (CN P1502 / MU1502 and ER MU1394) have never been tested in a car.
> - Before installing, make sure you can open the GEM and know how to restore stock.
> - If you want the stable version, use wired v0.4.7 below.

[Download v0.6.15-alpha][wireless-alpha]: one universal SD card. It picks the matching firmware profile by itself, and ships with `INSTALL.html`, a log card and a restore card.

| Region | PCM4 firmware | Tested in a car |
| --- | --- | --- |
| CN | `MHI2_CN_POG11_K0816` / MU0815 | Yes |
| CN | `MHI2_CN_POG11_P1502` / MU1502 | No |
| EU | `MHI2_ER_POG11_K5126_1` / MU1394 | No |
| US | `MHI2_US_POG11_K5186_1` / MU1476 | Yes |

**Other regions with the same MU:** a car from another region with the same MU may work with the matching profile, but this is untested and **at your own risk**. Every action first checks the unit's firmware files: if they don't match a known profile, the card refuses and changes nothing.

**Features**
- **Wireless CarPlay** over the PCM's own Wi‑Fi:
  - pairing through the PCM's Bluetooth;
  - the car dials known phones automatically;
  - the iPhone's new-phone prompt.
- **Alt Screen** cluster map over wireless, with the Standard and Cayenne 958 cluster layouts.
- **CarPlay settings page** in the PCM, including the wireless options.
- **Track info and Siri voice** over wireless.
- **Fallbacks:**
  - until wireless is confirmed working, every restart falls back to wired CarPlay;
  - after a firmware update, wireless switches itself off;
  - any firmware that doesn't match is refused and nothing is changed.
- **Restore and logs:**
  - Restore stock from the GEM, or with the restore card without the GEM;
  - a log card for start-up problems;
  - Collect logs in the GEM. The logs contain no phone or car identifiers.

**Before installing**
- Switch the car's Wi‑Fi on: **PHONE** page → **OPT** → **Set phone** → **Wi‑Fi settings**.
- On the universal card, run **PCM4_CarPlay_Advanced → Check firmware profile** first.

**Known issues**
- **CN K0816 / MU0815:** in rare cases the start-up screen stays blank while the camera and CarPlay still work. 0.6.15 includes a fix that has not yet been tested in a car.
- **Cluster:** switching the cluster back to map plus directions during a drive doesn't work yet.
- **Not tested:** a wired phone and a wireless phone at the same time.

See the [release notes][wireless-alpha] for full install and restore steps.

## Download wired v0.4.7

Choose the ZIP that matches the PCM firmware train and MU. These are
experimental SD installers. Their region checks, backup, install and restore
paths pass offline; USB projection and rendering on each vehicle are field
checks.

| Region | PCM4 firmware | SD package |
| --- | --- | --- |
| CN | `MHI2_CN_POG11_K0816` / MU0815 | [CN wired Alt Screen ZIP][cn-wired] |
| EU | `MHI2_ER_POG11_K5126_1` / MU1394 | [EU wired Alt Screen ZIP][eu-wired] |
| US | `MHI2_US_POG11_K5186_1` / MU1476 | [US wired Alt Screen ZIP][us-wired] |

New since v0.4.2:
- **CarPlay settings page** (CAR > CarPlay settings): a cockpit picture and a preview of the cluster view. Labels in English, German, French, Italian, Spanish and Chinese.
- **Cluster display choice:** Standard (448, the default) or Cayenne 958, for Cayenne 958.2 retrofits whose cluster shows the map in its top-left corner. Cayenne 958 is experimental.
- **Upgrade:** earlier v0.4.x users can install v0.4.7 over their current version. Existing settings are kept.

[Latest GitHub release][latest-release] · [v0.4.7 SHA-256 checksums][wired-checksums] · [Wired release verification](docs/research/PCM4_V04_WIRED_RELEASE_AUDIT_20261214.md)

### Install from SD1

1. Confirm you can open the M.I.B. Green Engineering Menu (GEM) before preparing the card.
2. Verify the ZIP checksum. Extract its contents to the root of a writable FAT32 SD card and insert it in SD1.
3. Open **PCM4_CN_Wired_CarPlay**, **PCM4_EU_Wired_CarPlay** or **PCM4_US_Wired_CarPlay** in GEM. Run **Back up CarPlay recovery files** and keep a copy of `pcm4-tests/backups/`.
4. Select **Install Wired CarPlay + Alt Screen** for the CAR settings page, or **Install Alt Screen without CAR page** for GEM controls only. Wait for **PASS**, fully restart the PCM and reconnect the iPhone by USB.
5. To undo the installation, select **Restore Stock CarPlay Files**, wait for **PASS** and fully restart the PCM.

The card installs application files on the matching firmware through GEM. It
is not a firmware update; firmware flashing and M.I.B. setup use their own
media and procedures. If an older installer left a lock, fully restart the PCM
before using v0.4.7. [Full SD setup and recovery instructions](docs/INSTALL_WITH_MIB.md)

### Firmware not listed? Export it for porting

The v0.4.2 release also has a read-only export card,
[`pcm4-export-porting-tool-v0.4.2-sd.zip`][export-tool]. It copies the files a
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

[latest-release]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/latest
[cn-wired]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.7/pcm4-cn-k0816-mu0815-wired-alt-screen-v0.4.7-sd.zip
[eu-wired]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.7/pcm4-eu-k5126-mu1394-wired-alt-screen-v0.4.7-sd.zip
[us-wired]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.7/pcm4-us-mu1476-wired-alt-screen-v0.4.7-sd.zip
[wired-checksums]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.7/SHA256SUMS.txt
[wireless-alpha]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/tag/v0.6.15-alpha
[export-tool]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.2/pcm4-export-porting-tool-v0.4.2-sd.zip

## Vehicle demos

Photos from development and test vehicles.

![CarPlay navigation on the PCM4 main display and instrument cluster](docs/images/cluster-navigation-demo.jpg)

*Separate navigation views on the center display and cluster, tall cluster layout.*

![CarPlay settings page in the PCM CAR settings, Simplified Chinese, on a CN PCM4](docs/images/carplay-settings-entry-demo.jpg)

*The CarPlay settings page in CAR settings, here in Simplified Chinese. It shows a cockpit picture with a preview of the cluster view.*

The page (CAR > CarPlay settings) follows the PCM language: English, German, French, Italian, Spanish, Simplified and Traditional Chinese. It controls:
- cluster CarPlay on or off;
- cluster mode: map, instructions or both;
- the cluster layout: Standard or Cayenne 958;
- turn hints, speed limit and arrival time.

## Guides

| Guide or upstream project | Use it for |
| --- | --- |
| [Install through M.I.B.](docs/INSTALL_WITH_MIB.md) | Prepare the SD card, choose an installer, restart, configure, collect logs and restore stock |
| [Build and adapt to other cars](docs/BUILD_AND_PORT.md) | Native and Java builds, firmware inputs, packaging and firmware-specific porting |
| [Documentation index](docs/README.md) | Current operation guides and historical firmware analysis |
| [M.I.B. — More Incredible Bash](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash) | Upstream SD launcher, GEM scripts and M.I.B. setup |

## Target and scope

| Item | Value |
| --- | --- |
| Vehicle | Porsche Macan, 718, Cayenne, 911 with PCM4 / MHI2 |
| Development reference | `MHI2_US_POG11_K5186_1` / MU1476 |
| Release compatibility | Wired: CN MU0815, EU MU1394 and US MU1476. Wireless alpha: also CN P1502 / MU1502. Each requires matching component identities. |
| Connection | USB in v0.4.7; wireless in the v0.6.15-alpha test pre-release |
| Video profile | 448×448, up to 30 fps; default safe area 240×360 at (104,44); 110×110 mm advertised size |
| Graphics and HMI route | NvSS output0, displayable 60, terminal 1, context 900 = [60] |

The cluster view shows the auxiliary navigation presentation rendered by the
iPhone, with automatic hand-over on the navigation pages and restoration of the
latest stock request. Native turn arrows and speed-limit fields need a separate
Porsche guidance data path and are follow-on work.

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

## Engineering notes

- [Complete install and restore](stage6/COMPLETE_INSTALL.md) and the [safe-area guide](stage6/SAFE_AREA.md)
- [Requirements and research](docs/research/PCM4_CARPLAY_CLUSTER_RESEARCH.md)
- [Audi versus Porsche comparison](docs/research/AUDI_PCM4_METHOD_COMPARISON.md)
- [MU1476 engineering record](docs/research/PCM4_MU1476_DISPLAY_PORT.md)
- [Session hooks](docs/research/IPHONE_SESSION_HOOKS_MU1476.md), [Java composition](docs/research/JAVA_COMPOSITION_MU1476.md) and [output/context trace](docs/research/NVSS_OUTPUT_CONTEXT_TRACE_MU1476.md)
- Earlier workflows, kept for reference: [PRERELEASE.md](PRERELEASE.md), [controlled test kit](controlled-test/README.md), [integration procedure](integration/README.md), [GEM stages](gem/README.md)

Some research notes describe earlier states of the investigation; the
engineering record has the current status.

## Source layout

| Directory | Contents |
| --- | --- |
| `native/` | Receiver hooks, crypto adapter, ARM guards, renderer and readiness protocol |
| `hmi/` | Porsche Java hand-over bridge, class patcher and tests |
| `profiles/` | MU1476 development profile |
| `stage6/` | Complete install/restore, preferences, GEM options and safe-area configuration |
| `stage7/` | Optional PCM CAR settings page |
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
sh stage6/tools/test-native.sh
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
