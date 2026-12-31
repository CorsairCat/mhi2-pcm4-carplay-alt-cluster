# Source for the wireless components built on the Audi project

Some of the wireless CarPlay binaries in our releases are built from
[luka-dev/mib2q-carplay-rgi](https://github.com/luka-dev/mib2q-carplay-rgi), which is GPL-3.0.
This folder holds every file we changed or added in that project, so that anyone can rebuild those binaries.
The rest of the project's source is in this repository already: `native/`, `wireless-us/` and `hmi/`.

Every one of these components is a copy of upstream commit
[`a76f469`](https://github.com/luka-dev/mib2q-carplay-rgi/tree/a76f46935a3047b9b3c1928cd58731a80218fbf7)
with our files laid on top. Only our changed and new files are kept here; all other files are unchanged upstream files.

## Audit (2026-12-24)

| Shipped binary | sha256 (first 16) | Folder here | Upstream files unchanged | Changed by us | New |
| --- | --- | --- | --- | --- | --- |
| `libcarplay_hook.so` (0.8.0; before MU1302 it was `0d4669dd625c5dc0`, 0.8.0-rc3 and rc4 were `eb3f5fb2e2ff8fe1`, 0.8.0-rc2 was `bdb9d1e4c4d98a6a`, 0.7.22 to 0.8.0-rc1 was `4a2f84e0eef8d2c2`, 0.7.20 `c862f4a43c614005`, 0.7.15 to 0.7.19 was `fdb797df2207fa64`, 0.7.14 `39de99babf3ca037`, 0.7.13 `0e4f6114b1dcfb08`, 0.7.5 to 0.7.12 `4a97e4907e132d43`) | `90d810f1c7fb27c5` | `hook/` | 3380 | 46 | 14 |
| `wireless-daemon` (0.8.2; 0.8.0 was `d76b27515e342c29`, 0.8.0-rc3 and rc4 were `89a1ba0a83139044`, 0.8.0-rc2 was `6c5f98a9f5905125`, 0.8.0-rc1 was `80f914e5256c59c6`, 0.7.23 `e6cdb20910dfb44e`, 0.7.19 to 0.7.22 `a4eac0fb7ecf67d1`, 0.7.17 and 0.7.18 `a8fb5e0441433083`, 0.7.10 to 0.7.16 `59b967d210645a2c`) | `cc99f949554a51a0` | `daemon/` (= upstream `wireless/daemon`) | 85 | 17 | 8 |
| `libsi_adapter.so` (0.8.0; 0.8.0-rc2 to rc4 was `b202bf8e2dedd352`, 0.7.16 to 0.8.0-rc1 was `96fafb1fe4385004`, 0.7.14 and 0.7.15 `702c9fd09a04e860`, 0.7.5 to 0.7.13 `0dd0daf9a803c166`) | `ac874c2731f133e4` | `si-adapter/` (= upstream `wireless/si`) | 51 | 13 | 3 |

Verified on 2026-12-24: `assemble.sh` followed by the build commands below gives each of the three shipped binaries byte for byte (same sha256). For 0.7.14 the hook and the SI adapter were rebuilt and checked again; the daemon source has not changed since. For 0.7.15 only the hook changed (phone and call state into the stock dio_manager: `wireless/receiver_bridge/dio_telephony.{c,h}`, `hook/wireless/dio_bridge_telephony.c`, and the replay test `wireless/receiver_bridge/test_tel/`). On 2026-12-25 `assemble.sh` and the hook build gave `fdb797df…` byte for byte again. For 0.7.16 the SI adapter and the SI patcher changed (a USB iPhone plugged in during wireless CarPlay only charges: new adapter slot for a sixth SI hook at the iAP1 launch trigger, a `creat64` interposer for SI's iAP1 launch flag, `si_adapter.map`, and the Unicorn test `test_si_iap1_trampoline.py`); on 2026-12-25 `assemble.sh` and the SI adapter build gave `96fafb1f…` byte for byte. For 0.7.17 only the daemon changed (`control.rs`, `lib.rs`, `recovery.rs`, `stall_watch.rs`: the stall watchdog stands aside once the phone sent 0x4300, and a busy SI START is retried every 0.5 s); its 227 host tests pass in the toolchain image, and the build gives `a8fb5e04…`. For 0.7.20 only the hook changed (`wireless/receiver_bridge/dio_symbols.h`: the MU1022 dio_manager rows, plus `test_dio_symbols.c`); on 2026-12-27 `assemble.sh` and the hook build (stamp `2026-12-27_v0720`) gave `c862f4a4…` byte for byte. The SI patcher takes MU1022 in MU1101 mode. For 0.7.22 only the hook's route guidance changed (`hook/routeguidance/rgd_hook.c`: a route state 0 from the phone is still held, but no longer clears the stored maneuvers, which iOS never sends twice, and a source rename inside a route start no longer drops the route's maneuvers; numbers-only `rgd` lines in `carplay_hook.log`; test `tests/rgd_timeout_race_test.c`). On 2026-12-28 the 0.7.15 tree with this change and stamp `2026-12-28_v0721rgd2` gave `8008ad64…` byte for byte; the same change on the 0.7.20 tree (MU1022) gives the shipped `4a2f84e0…`. For 0.7.23 only the daemon changed (`wifi_ie.rs`, `lib.rs`, `bt_reconnect.rs`: before each Bluetooth dial the dialler asks the Wi-Fi monitor thread for one `sys_cfg_bss_status`; a stopped hotspot, at ignition off with the PCM still on, pauses all dialling until it is back; the first dial after the hotspot came up, at start-up or after a stop, is not delayed; no answer in 3 s or a driver error dials as before). On 2026-12-28 its 229 host tests pass in the toolchain image and the build gives `e6cdb209…`. For 0.8.0-rc1 only the daemon changed, and a new uaputl patcher was added. The daemon changes are in `coordinator.rs` (new), `lib.rs`, `wifi_ie.rs`, `recovery.rs`, `stall_watch.rs`, `handover.rs` and `bt_reconnect.rs`. One car state (Available, In-Use wired or wireless, Wireless Paused) and one action gate now sit in front of every dial, start, retry, Wi-Fi connect and redial close. The 0.7.23 per-dial hotspot query is gone: the Wi-Fi monitor thread reads the hotspot marker that the patched `uaputl` writes, and a stop moves the car straight to Wireless Paused. On 2026-12-28 its 243 host tests pass in the toolchain image and the build gives `80f914e5…`. For 0.8.0-rc2 all three changed. On 2026-12-29 the unchanged trees first rebuilt the shipped `4a2f84e0…` and `96fafb1f…` byte for byte.
- The daemon (`coordinator.rs`, `lib.rs`, `recovery.rs`, `si_control.rs`, `receiver_control.rs`, `bt_reconnect.rs`, `wifi_ie.rs`) gains two phone states. Awaiting user covers the time the stock CarPlay popup is open, read from the HMI's `/tmp/pcm4-wireless-popup`; nothing times out, redials or resets then. Rejected covers a declined popup or auto connect off; the gate holds dial, START, retry, Wi-Fi connect and redial close for that phone until a PCM tap on it, delete and re-pair, or the next drive. A phone that reports CarPlay unavailable is not rejected: as in 0.7.23 its link stays open and only the stall watchdog leaves it alone this drive. When the car pauses (hotspot stopped, standby) while SI has taken a START but no video has come, the receiver is reset, so the start runs again as a first START once the car is Available. Recovery's old `Blocked` stage is now `Held`, and the receiver's `Blocked` phase is `WiredPreempted`. Its 248 host tests pass, and the build gives `6c5f98a9…`.
- The SI adapter (`si_wire.h`, `si_policy.h`, `si_policy.c`, `si_controller.c`, `si_native.c`, `test_si_controller.c`) gets new results: `NOT_TAKEN` 8 (the car's SI did not take the connect; was `DENIED`), `REJECTED` 9 and `REJECTED_SAVED` 10 (popup declined this drive, or for good). `DENIED` 7 now means only wireless off or auto connect off. The build gives `b202bf8e…`.
- The hook (`hook/framework/airplay_seams.c`, `carplay_hook.exports.map`, `tests/audio_interposer_test.c`) runs one full `AirPlayReceiverSessionTearDown` per session. Stock frees the AirTunes clock and jitter buffers without clearing them, so a second full teardown double-frees. A later teardown of a torn-down session is skipped and logged. `AirPlayReceiverSessionCreate`, a new export, clears the mark for a new session at a reused address. The interposer test passes plain, with ASan/UBSan and with TSan. The build (stamp `2026-12-29_v080rc2`) gives `bdb9d1e4…`.

For 0.8.0 only the hook changed (`hook/routeguidance/rgd_hook.c`): the `rgd upd` line is written only when the route state, the source name or its route-guidance flag changes. iOS repeats the source name in every frame, so rc3 still wrote about one line a second on a route. The rc3 tree rebuilds `eb3f5fb2` byte for byte first; the route-guidance host test passes.

0.8.0 adds the MU1302 profile (the MU1101 code relinked), which changes the hook and the SI adapter for every profile. Both additions are chosen only on MU1302's own values; every other profile resolves as before.
- The hook (`wireless/receiver_bridge/dio_symbols.h`, `test_dio_symbols.c`): MU1302 dio_manager rows, chosen on its CDIOManager vtable 0x1a65b0. The tree above rebuilds `0d4669dd` byte for byte first; with the rows the build (same stamp) gives `90d810f1…`. `test_dio_symbols` passes on the nine stock dio_managers.
- The SI adapter (`si_runtime_guard.c`, `test_si_region_gate.c`, `test_si_guard_layout.py`): the MU1302 cave header (controller 0x1c7c48; PCM4, no state-18 release). The rc2 tree rebuilds `b202bf8e` byte for byte first; the build gives `ac874c27…`. The region gate test passes, and the layout test passes on eight stock SI files (111 checks).
- The SI patcher (`patchers/si_wireless_patcher.py`): MU1302 mode. It reproduces every shipped region SI image from its stock file.

For 0.8.0-rc3 the daemon and the hook changed, only in what they log; the SI adapter is the rc2 build.
- The daemon (`control.rs`, `wifi_ie.rs`): once a phone is authenticated, routine messages (now playing, route guidance, call state, communications, power) are logged once per kind and then only as a count every 500, and a Wi-Fi station line needs a 10 dB signal change (was 6 dB). Its 249 host tests pass in the toolchain image, and the build gives `89a1ba0a…`.
- The hook (`hook/routeguidance/rgd_hook.c`, `hook/vehicle/vehicle_hook.c`): the numbers-only `rgd upd` line is written only on a route state change or a source frame, the `rgd man` warning line is gone (the info line stays), and `VehicleStatusUpdate sent` is logged for the first send only. The host tests in `scripts/run_tests.sh` give the same results as for rc2, and the build (stamp `2026-12-29_v080rc3`) gives `eb3f5fb2…`.

For 0.8.0 the daemon changed for first pairings (`first_pair.rs` new, `lib.rs`, `bt_reconnect.rs`). A first-pairing call (new bond, or the pairing window) that the car cancelled because it paused, was in use or another phone's link opened now waits until the car is free, for as long as the phone's 10-minute pair tag lasts; other new-phone calls keep the old 20 s, and a dropped call is logged. A pairing-window call that finds the same phone on its own link with no session (it reported CarPlay unavailable, or the link is 45 s old with no offer) closes that link and dials the phone. A round of dials is never restarted. On 2026-12-30 the unchanged rc3 tree first rebuilt `89a1ba0a…` byte for byte; with the change its 257 host tests pass in the toolchain image and the build gives `d76b2751…` (twice).

For 0.8.2 only the daemon changed (`usb_phone.rs` new, `lib.rs`). When the cable is pulled, the daemon dials the phone that was plugged in. The wired add-on (`wireless-us/iap2/`, our own code, built with the hook's unchanged route-guidance files) writes that phone's Bluetooth address, from iAP2 0x4E0E, to `/ramdisk/var/run/pcm4-wireless/usb-phone`. At the wired release the daemon reads and removes that record and dials the phone first with a first-pairing call. It does not dial the phone when it is declined, refused, reported CarPlay unavailable, was deleted this drive, or is denied, or when wireless or auto connect is off. A record left from before the daemon started is dropped. A wired release that arrives while a pass is running now waits for the next pass instead of being lost. Its 264 host tests pass in the toolchain image, and the build gives `cc99f949…` (twice).

`hook/` also holds our changes to upstream's binary patchers (`deploy/binpatch/`), the receiver bridge and the vehicle helper `hook/vehicle/pcm4_vdata.c`.

## Binary patch tools (`patchers/`)

These tools change stock firmware files on the unit, or our own builds. Each one checks every patch site against the expected bytes before writing.

| Tool | What it patches | Based on |
| --- | --- | --- |
| `si_wireless_patcher.py` | the stock `smartphone_integrator` of every supported MU (wireless CarPlay entry points; from 0.7.16 also the iAP1 launch trigger). MU1502 is the MU1476 file with other build information: `wireless-us/derive_mu1502_si.py` moves the MU1476 patch onto it | upstream `deploy/binpatch/si_wireless_patcher.py`. 0.8.0-rc4: also takes the stock MU1101 (`448b6376`) and MU1022 (`76242328`) files; the earlier pins `b33dd55b` and `06a118d9` carry a third-party FEC unlock (one word at 0x480fc), so the rc4 images are the old ones with that word restored. 0.8.0: MU1302 mode for the stock MU1302 file (`b829f359`, the car's `d0e0e923` with the word at 0x48104 restored): the MU1101 patch sites + 8 |
| `binpatch.py` | helper used by the patchers | upstream `deploy/binpatch/binpatch.py` (unchanged) |
| `btstack_patcher_pcm4_mu1476.py`, `btstack_patcher_pcm4_mu1502.py` | the stock Bluetooth stack (graft from upstream `wireless/graft`) | upstream `deploy/binpatch/btstack_patcher.py` |
| `uaputl_hotspot_patcher.py` | the stock `uaputl` (both known builds: MU0815/0816/0818, and MU1022 and later). After each successful `bss_start` / `bss_stop` it writes `started` / `stopped` to `/ramdisk/var/run/pcm4-wireless/hotspot`; the wireless install (`manage.sh`) writes the patched copy over the stock one and keeps the stock file, which Restore stock puts back (from 0.8.0; the 0.8.0-rc1 daemon's `wifi_ie.rs` comment still says it is linked in RAM, which was the first design: changing a doc comment changes the daemon binary, so it waits for the next daemon build) | ours |
| `patch_cayenne_hd.py` | our own `libpcm4-carplay.so` and cluster renderers (Cayenne 958 480x512) | ours |

The per-MU base files (`wireless-us/history/derive_*_base.py`) and the HMI add-on patchers (`wireless-us/hmi/Patch*.java`) are already in this repository.

## Rebuild

```sh
sh gpl-source/assemble.sh /path/to/workdir
```

`assemble.sh` checks out upstream `a76f469` and writes three full trees: `hook-tree/`, `daemon-tree/` and `si-tree/`.
Each tree is a git checkout, because the hook's build ID embeds the revision (`a76f469-dirty`). Build them with the QNX 6.5 ARMv7 toolchain from [luka-dev/qnx65-armv7-toolchain](https://github.com/luka-dev/qnx65-armv7-toolchain), commit `baa45224f18a`:

| Tree | Command |
| --- | --- |
| hook | `QNX_TOOLCHAIN_VARIANT=8.5 python3 hook/wireless/build_pairing.py`, then `HOOK_AUDIO=0 CARPLAY_BUILD_STAMP=2026-12-29_v080rc3 QNX_TOOLCHAIN_VARIANT=8.5 bash scripts/build_hook_wireless.sh` |
| daemon | `qnx-cargo build --locked --manifest-path wireless/daemon/Cargo.toml --bin wireless-daemon --features local-only-without-uplink` |
| SI adapter | `bash wireless/si/build_si_adapter.sh --stage2` |

Upstream's `hook/wireless/build_opus.py` needs Python 3.11.4 or newer, or the Opus 1.5.2 archive already unpacked in `build/wireless-codecs/`. The SI adapter build uses the Docker image tag `pcm4-qnx65-armv7:8.5-baa45224f18a`, which is the same toolchain image. The daemon needs the Rust variant of the toolchain image (`qnx-cargo`).

## What is not here, and why

Porsche, Harman, Apple and QNX firmware is not here, and neither are extracted stock binaries or OEM classes. We do not own them, and the GPL does not cover them.
The patchers work on the copy already in your car. The firmware inputs come from your own unit.
