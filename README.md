# Porsche PCM4 Wireless CarPlay and Cluster Projection

[![Latest release](https://img.shields.io/github/v/release/CorsairCat/mhi2-pcm4-carplay-alt-cluster?sort=date&label=latest%20release)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/latest)
[![Latest pre-release](https://img.shields.io/github/v/release/CorsairCat/mhi2-pcm4-carplay-alt-cluster?include_prereleases&sort=date&label=pre-release&color=orange)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases)
[![Total release downloads](https://img.shields.io/github/downloads/CorsairCat/mhi2-pcm4-carplay-alt-cluster/total?label=release%20downloads)](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases)

Wireless CarPlay and a CarPlay map in the instrument cluster for Porsche PCM4: Macan, 718, Cayenne, 911.
Firmware not supported? Export it with the export tool and upload it to [Issues](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/issues): see the [step-by-step guide below](#firmware-not-listed).

> [!CAUTION]
> **本项目是 GPL-3.0 自由软件，完整源代码公开免费。**
> - 无论原样出售，还是改界面、换名后出售，都必须向买家提供完整源代码（[`gpl-source/`](gpl-source/README.md)）；闭源或换牌出售属违法。基于 [M.I.B.](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash)（GPL-2.0）的作品同样适用。
> - 自称保时捷工程师出售"新版 PCM4 系统"的都是假的：真正的固件升级会改变 MU 版本号。各地区最新固件约为 MU15xx，大众集团已停止 MIB2H 平台开发，不会再有新固件。K1234 类似的是SW Train号，通常与MU会一起更新。
> - 所谓"1703"版本，多为用 M.I.B. 换图标，但会把 1703 写入保存软件版本的 EEPROM，可能影响之后的正式升级。

> [!CAUTION]
> **CarPlay enabled by a patched `smartphone_integrator`? MU1101 or MU1022 car? Read this first.**
>
> Many CN cars had CarPlay switched on by a third-party patch to `smartphone_integrator` that forces every feature code (FEC) on. Our wireless CarPlay runs a copy built from the stock file, without that patch.
> - **Enable CarPlay properly with M.I.B. first:** GEM > m.i.b. > add FECs / CP/AA coding (FEC `00060800`; [guide](https://stormeye818.github.io/porsche-carplay-tool/)). Without it, wireless CarPlay may be refused.
> - **MU1101 and MU1022, any version before 0.8.0-rc4:** our earlier cards installed that patch with wireless CarPlay. Enable CarPlay with M.I.B., then update.
> - The card accepts the stock file and the known patched files (MU0818, MU1101, MU1022, MU1302, MU1502) and warns when your car has a patched one. Wired CarPlay keeps your own file; **Restore stock** puts everything back.
>
> **中文：** 许多国内车辆的 CarPlay 是用第三方修改的 `smartphone_integrator`（强制所有 FEC 生效）开通的。本项目的无线 CarPlay 使用由原厂文件生成的版本，不含该修改。请先用 M.I.B. 正式开通 CarPlay（FEC `00060800`），否则无线 CarPlay 可能被拒绝。**MU1101 / MU1022 车主**：0.8.0-rc4 之前的卡会把该修改一并装入，请先用 M.I.B. 开通，再更新。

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

- **Wired CarPlay** with the cluster map and settings page: one card for every supported firmware (the card's **Install Alt Screen only**).
- **Wireless CarPlay** (stable from 0.8.0, after many car tests):
  - uses the PCM's own Wi‑Fi and Bluetooth;
  - new iPhones pair through the voice key or the settings page; the car dials known phones automatically;
  - track info and Siri work over wireless;
  - sends the car's GPS position to the iPhone over the Wi‑Fi CarPlay link (from 0.7.8; 0.7.7 offered it on Bluetooth, where current iPhones' requests were lost, so Maps used the phone's own GPS). An iPhone that never opens the Wi‑Fi link gets it over Bluetooth from its second connection;
  - sends the car's speed, acceleration and yaw rate to the iPhone, so CarPlay Maps keeps your position in tunnels and car parks where GPS drops out. Acceleration and yaw start after the car calibrates them during a short drive; switch them off with **Motion data** on the CarPlay settings page.
- **Cluster map:** the iPhone draws a separate CarPlay navigation view for the instrument cluster. It is not a mirror of the center screen.
- **CarPlay settings page** in **CAR** → **Settings** (bottom-right gear icon) → **Vehicle** (vehicle settings) → **CarPlay settings**. It controls:
  - the cluster map on or off;
  - map, instructions or both;
  - the cluster layout (Standard, or Cayenne 958 for 958.2 retrofits; from 0.7.7 the iPhone draws the 958 map at 480×512 and the PCM scales it down, so apps look sharp);
  - turn hints, speed limit and arrival time;
  - the wireless start wait (from 0.7.9): how long the car waits after the iPhone joins its Wi‑Fi before CarPlay starts, 15 s (default), 10 s, 5 s or 1 s, picked in a popup.

  The last row shows the installed version and whether it is the wired or the wireless build.

  It follows the PCM language: English, German, French, Italian, Spanish, Chinese, Japanese and Russian.
- **Safe install:**
  - every action checks the PCM's firmware files first, and refuses and changes nothing on any mismatch;
  - Restore stock puts back every original file.

<p align="center">
  <img src="docs/images/cluster-navigation-demo.jpg" alt="CarPlay map on the center display and in the instrument cluster" width="49%">
  <img src="docs/images/carplay-settings-entry-demo.jpg" alt="CarPlay settings page in CAR settings" width="49%">
</p>
<p align="center"><sub>Left: CarPlay map in the instrument cluster. Right: the CarPlay settings page.</sub></p>

## Supported firmware

All of these are covered by the one 0.8.0 universal card: wired CarPlay with the cluster map on every firmware, and wireless CarPlay.

| Region | PCM4 firmware | Tested in a car |
| --- | --- | --- |
| CN | `MHI2_CN_POG11_K0816` / MU0815 | Yes |
| CN | `MHI2_CN_POG11_P0818` / MU0818 | Yes |
| CN | `MHI2_CN_POG11_P1022` / MU1022 | Yes |
| CN | `MHI2_CN_POG11_P1101` / MU1101 | Yes |
| CN | `MHI2_CN_POG11_P1302` / MU1302 | No (from 0.8.0) |
| CN | `MHI2_CN_POG11_P1502` / MU1502 | Yes |
| EU | `MHI2_ER_POG11_K5126_1` / MU1394 | Wired only (wireless not car-tested) |
| JP | `MHI2_JP_POG11_P0816` / MU0816 | Yes |
| US | `MHI2_US_POG11_K5186_1` / MU1476 | Yes |

- **US and EU cars: update to the latest firmware first.** MU1476 (US) and MU1394 (EU) are the latest PCM4 firmware for these regions and include Porsche's own fixes for stock bugs. If your US or EU car runs an older MU, we suggest upgrading it to MU1476 or MU1394 before installing CarPlay.
- **Not sure which firmware you have?** Every card checks the PCM's firmware before it changes anything, so a card for the wrong firmware just refuses.
- **Other regions with the same MU** may work with the matching card, but untested and **at your own risk**. On any mismatch the card refuses and changes nothing.
- **Firmware not in the table?** Follow the [export guide](#firmware-not-listed) to send it for porting.

## Download

[Download v0.8.2][wireless-release]: one universal SD card that picks the matching firmware profile by itself. The release has `INSTALL.html`, a log card and a restore card.

- **Wired only:** select **Install Alt Screen only**: wired CarPlay, the cluster map and the settings page, no wireless.
- **Wired + wireless:** select **Install or upgrade CarPlay**.

> [!IMPORTANT]
> **Wireless CarPlay is considered stable from 0.8.0**, after many drives on the car-tested firmware versions in the table above.
> - It changes system files on the PCM (Bluetooth and CarPlay services, firewall).
> - EU (MU1394) and MU1302 have never run wireless in a car.
> - Until a wireless session is confirmed, every restart falls back to wired CarPlay.
> - Make sure you can open the GEM and know how to restore stock before installing.
> - If you only want the cluster map, use **Install Alt Screen only**.

**Known issues**
- **CN cars with a patched `smartphone_integrator`:** the known third-party FEC patch (seen on MU0818, MU1101, MU1022, MU1302 and MU1502 cars) installs with a warning, but wireless CarPlay may be refused if CarPlay depends on that patch. Enable CarPlay with M.I.B. + FEC instead (see the caution at the top). Any other modified file is refused and nothing is changed.
- **CN wireless:** a session can drop a few minutes in after the iPhone's Bluetooth link drops; a cable connection brings it back. Cause still open.
- **CN P1502:** start-up can hang at the logo with wireless installed. Cause still open; Restore stock returns the car to stock.
- **Black start-up screen:** in rare cases the start-up screen stays blank while the camera and CarPlay still work (seen on CN MU0815). A fix is included for every firmware version but not yet tested in a car.
- **JP MU0816 (one report):** wireless CarPlay sometimes shows up on the iPhone but doesn't connect, and iPhone settings shows the car under another car's name. Under investigation; logs from the log card help.
- **Cluster:** switching back to map plus directions during a drive doesn't work yet.
- **Car GPS to the iPhone (new in 0.7.8):** tested on US MU1476 (0.7.9): the iPhone asks for the car's location on the Wi‑Fi link.
- **Wireless start wait (0.7.9, fixed in 0.7.10):** tested on US MU1476: the popup, the saved 5 s wait and no extra phone calls. With 0.7.9 a 5 s wait still took 12 s; the 0.7.10 fix is not yet tested in a car.
- **Wireless start wait row missing in 0.7.11 (fixed in 0.7.12):** the 0.7.11 settings page had no Wireless start wait row. A wait chosen before still applied; 0.7.12 brings the row back.
- **Long "loading Home" after start-up (fixed in 0.7.11):** if the PCM was switched off on the CarPlay screen, it showed "loading Home" for 35–50 s at the next start (seen on US MU1476 and CN MU1101), because wireless CarPlay can only connect after start-up. From 0.7.11 such a start opens Home, and CarPlay takes the screen when the iPhone connects. Not yet tested in a car.
- **Late car Wi‑Fi:** with the car unlocked but the ignition off, the PCM's own Bluetooth start-up waits, and the car Wi‑Fi (and wireless CarPlay) comes up only with the ignition or after about 2 minutes. This is the stock behaviour.
- **Not tested:** a wired and a wireless phone at the same time.

## Install

You need the M.I.B. Green Engineering Menu (GEM); see [M.I.B.](https://github.com/Mr-MIBonk/M.I.B._More-Incredible-Bash). Keep the engine running or a charger connected during every action. The card installs files through the GEM; it is not a firmware update.

1. Extract the universal card to SD1. In GEM, run **PCM4_CarPlay_Advanced → Check firmware profile**. The first line must name your firmware.
2. Open **PCM4_CarPlay** and run **Back up CarPlay recovery files**; copy `pcm4ac-kit/backups/` off the card.
3. **Wired only:** select **Install Alt Screen only**, wait for **DONE**, restart the PCM once and connect the iPhone by USB.
4. **Wired + wireless:** turn on the car's Wi‑Fi first (**PHONE** → **OPT** → **Set phone** → **Wi‑Fi settings**; if **Wi‑Fi settings** is missing, run **PCM4_CarPlay_Advanced → Enable WLAN coding (then restart PCM)** or enable WLAN in M.I.B. first, then restart once), then follow `INSTALL.html` from the release.

Upgrading from any 0.6.x or 0.7.x keeps your settings and pairing: select the same install item again. The old wired v0.4.x cards are replaced by this card; a car with v0.4.x installed upgrades the same way. If the card says a file differs, nothing is changed: run **Restore stock**, restart, then install.

## Restore and troubleshooting

- **Restore stock** in the GEM puts back every original file, wired and wireless. Without the GEM, use the restore card from the release.
- **REFUSED:** nothing was changed, and the message says why (usually the firmware doesn't match). On the universal card, GEM prints every profile and scrolls to the last one (`mu1502`); open `pcm4-select/detected.txt` on a computer and check only your own `== profile muXXXX` section for the actual `MISMATCH` line.
- **Wireless CarPlay doesn't start after unplugging the cable:** from 0.8.2 the car calls the iPhone that was plugged in when you unplug it. If the iPhone still never offers wireless, open **Settings → General → CarPlay** on the iPhone, pick this car and select **Forget This Car**, or turn CarPlay off and on again for the car. Then plug in again, allow CarPlay, and unplug.
- **Problems:** run **Advanced → Collect logs** in the same drive, or use the log card for start-up problems. Attach the `pcm4ac-kit/logs/` folder to an issue. The logs contain no phone or car identifiers.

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
| `wireless-us/hmi/base/` | Settings store, storage and CAR-screen hooks the add-on jar carries from its base jar |
| `wireless-us/` | Wireless test-card scripts, packagers, build patches and host checks |
| `gpl-source/` | Our changes to the Audi project's wireless hook, daemon and SI adapter, and the binary patch tools, with the sha256 of each shipped build ([how to rebuild](gpl-source/README.md)) |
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
sh tools/test_pcm4_wired_hook.sh
```

The runtime tests use localhost sockets and synthetic graphics functions. Target
builds need a QNX ARM toolchain (macOS Clang does not provide the QNX runtime)
and firmware inputs that are not in this repository; see
[Build and adapt to other cars](docs/BUILD_AND_PORT.md) and `hmi/README.md`.
Firmware, extracted libraries, converted OEM classes and vehicle evidence are
never committed.

The wireless hook, daemon and SI adapter are built from
[luka-dev/mib2q-carplay-rgi](https://github.com/luka-dev/mib2q-carplay-rgi) (GPL-3.0)
with our changes. [`gpl-source/`](gpl-source/README.md) holds every file we
changed or added, `assemble.sh` to rebuild the full trees, and the build commands.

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
[wireless-release]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/tag/v0.8.2
[export-tool]: https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/download/v0.4.2/pcm4-export-porting-tool-v0.4.2-sd.zip
