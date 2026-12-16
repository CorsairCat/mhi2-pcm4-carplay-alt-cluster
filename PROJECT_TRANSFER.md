# PCM4 CarPlay project transfer

Updated 2026-12-16. This checkout is `/Users/zhangchengyu/Desktop/mhi_carplay`. The working branch has ongoing wired and wireless changes. Preserve unrelated workspace edits. Keep extracted firmware, third-party payloads, raw diagnostic archives and experimental SD images under `private/` or in the approved local evidence store. This note records results and reproduction paths without copying phone identifiers or raw dumps.

## Current deliverables and scope

- Public wired release **v0.4.2** provides separate CN, EU and US wired Alt Screen SD archives and recovery. The archive set and `SHA256SUMS.txt` are under `private/releases/v0.4.2/`. Generation and audit pointers are in `docs/BUILD_AND_PORT.md` and `docs/research/PCM4_V04_WIRED_RELEASE_AUDIT_20261214.md`. [Public wired release](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/tag/v0.4.2)
- The current private wireless investigation is **CN K0816 / MU0815**, following the latest field-test scope. General experiments outside that scope use US as the default. EU MU1394 was ported for wired only. Keep experimental wireless components out of wired release archives.
- CN A8 follow-up SD card is `private/releases/pcm4-wireless-release-2026-12-16/cn-a8-admission/pcm4-cn-k0816-mu0815-carplay-full-r2-a8-admission-sd.zip`. It has **Test Wireless CarPlay**, **Install Wireless CarPlay**, **Reset to Working Wired CarPlay**, **Collect Wireless Evidence**, wired installation and backup. It has passed offline tests and awaits a vehicle run. Use the adjacent checksum.
- CN A9 drain-bound card (supersedes A8 admission for the next vehicle run): `private/releases/pcm4-wireless-release-2026-12-16/cn-a9-drain-bound/pcm4-cn-k0816-mu0815-carplay-full-r2-a9-drain-bound-sd.zip`, built by `wireless-us/package_cn_a9.py` from the A8 admission card. A7 and A8 showed that SI never left drain after a failed START (more than 100 s and 78 s), while the A8 patch had removed the 12 s escape. A9 adds `cn-a9-si-drain.patch`: SI releases a wireless child after 10 s of native idle while its PID still answers `kill(0)`, and logs `[si-drain]`. It adds `cn-a9-daemon.patch`: the daemon trusts SI global idle after the same bound and repeats the cleanup warning every 30 s. The callback probe logs class load and the first call. Evidence adds `si-log-tail.txt` and `native-crash/retained-pids.txt` and redacts MACs in `runtime-tail.txt`. PF is checked every 10 s instead of every 2 s, and the boot wait is now 15 s. Build tree: `home:~/dev/pcm4-qnx-toolchain/pcm4-cn-a9.A3PmYA`; the original SI source rebuilds byte-identical to the shipped adapter. The A8 receiver hook is unchanged. Install Wired CarPlay + Alt Screen once from this card before the trial so PCM loads the new callback. **Superseded before car test by `log_A9.zip`, which came from the A8 admission card:** the receiver reached `phase=native-startService` in 123 ms. The Porsche HMI never issued `DSICarplay.startService` within 12 s, so the bridge returned NOT_READY (`rejected operation 1: 1`). After cancel, the child exited (`alive=false`, `native_state=18`), but SI kept `app=0`, and the daemon reissued cancel/removal indefinitely. The A9 drain bound covers only `app==-1` with a live PID, so it would not clear this state. The HMI caller is `de.audi.app.terminalmode.smartphone.carplay.CarPlayDSIManager.startService(TMState)`, driven by the terminal-mode state machine.
- CN A10 HMI-settle card (supersedes A9; next vehicle run): `private/releases/pcm4-wireless-release-2026-12-16/cn-a10-hmi-settle/pcm4-cn-k0816-mu0815-carplay-full-r2-a10-hmi-settle-sd.zip`, built by `wireless-us/package_cn_a10.py` from the A9 card.
  - **Root cause, from the stock HMI bytecode:** the daemon's `begin()` sends HELLO, UPSERT and ACTIVATE within milliseconds, so SI's `connect_fn` sends DSI CONNECTED (state 1) right after publishing the phone.
    - The HMI handles `updateDiscoveredDevices` asynchronously and debounces it: `TMDeviceControl` message 16, 0 ms, or 2000 ms when the user-accept state is not stored.
    - Until then the device is in `NotDiscoveredState`, which drops `connectionStateConnected`.
    - Only `ReadyForConnect.connectionStateConnected` goes to `ActivatingSubsystem`, which calls `CarPlayDSIManager.activate` and then `startService`. That path has no consent gate.
  - `cn-a10-si-settle.patch` (applied on top of A9): SI answers `SI_BUSY` to ACTIVATE until the record has been published for 3.5 s (`published_ms`, which is not reset by a re-UPSERT), and logs `[si-settle]`. The daemon's existing busy retry, every 2 s and up to 5 times, re-admits the phone. `[si-publish]` logs record words 0..0x1c (transport at 0x18, type mask at 0x1c), with no name or address.
  - `cn-a10-daemon.patch`: once the receiver has exited but SI still holds `app=0` (A9: state 18), cancel/removal reissues back off 4, 8, 16, then 32 s instead of a fixed 4 s, and the log includes `native_state`. This does not force native idle: the A9 log does not show what finishes state 18.
  - `wireless-us/hmi/PatchCnSmi.java` and `CnSmiProbe.java` add one probe call at the entry of 15 methods in 7 stock classes, each pinned by SHA-256 and type-checked by `CnSmiProbeTest`:
    - SI DSI listener discovery and connection state;
    - `TMDeviceControl.setConnectionStateByDSIState`;
    - NotDiscovered, Discovered, ReadyForConnect and ActivatingSubsystem methods;
    - `CarPlayDSIManager.activate`.

    It writes `/tmp/pcm4-smi-callback.log`, which evidence collects as `hmi-smi.txt`. Addresses appear only as length plus hash.
  - Expected good run: `[si-settle]` followed by START success, then in `hmi-smi.txt` `ReadyForConnect.connectionStateConnected`, `ActivatingSubsystem.enter` and `CarPlayDSIManager.activate`. If `Discovered.enter` is followed by a disconnect, check for a stored NATIVE_SELECTED user-accept state.
  - Build tree: `home:~/dev/pcm4-qnx-toolchain/pcm4-cn-a10`.
  - Gates: daemon 175 tests, SI controller ASan/UBSan, gem gate, combined CN, saved CN and hook audit pass. `test_cn_firewall.py` fails with the known "Factory profile directory unavailable" error.
  - Install Wired CarPlay + Alt Screen once from this card so PCM loads the new HMI add-on.
  - `log_A10.zip` came from the **A9** card (daemon `a9524fd0…`, SI `f60e2bed…`) and reproduced log_A9:
    - START, then `phase=native-startService` at 142 ms, then the 12 s NOT_READY.
    - Native SI went through states 5, 6, 7 and then 18 with the receiver dead and `app=0`; the daemon reissued cancel. The A9 drain bound never fired, as expected.
    - There were no new cores: all four dio_manager cores match A8.
    - Evidence reported "CN Bluetooth callback add-on differs from this SD card" and no `pcm4-bt-callback.log`, so the card's HMI add-on was not installed.
    - This run therefore gives no HMI-side data. It changes nothing in A10, but A10's `hmi-smi.txt` needs the add-on installed from the A10 card.
- `log_A11.zip` (A10 card, A10 add-on installed): the settle worked. SI logged `[si-publish] device=24 words=00000018 5b280000 0 0 000005ac 65000000 00000002 00000002` (vendor 0x05ac, transport 2, CarPlay mask 2), then `[si-settle]` 3490 ms and 1392 ms, and the daemon's busy retry started the phone.
  - The HMI still never called `startService`: `native-startService` at 237 ms, then the 12 s deadline, then state 18 for more than 80 s. RFCOMM generation 3 stayed queued behind that cleanup.
  - Neither `pcm4-smi-callback.log` nor `pcm4-bt-callback.log` existed, so no probe code ran or could see the flag. Two suspects:
    1. The hooked classes kept the JXE's major 49, while every class in the working Alt Screen add-on is major 48.
    2. `manage.sh` creates `/mnt/app/root/pcm4-wireless` under umask 077 (mode 0700), which hides `cn-hmi-callback` from a non-root HMI.
- CN A12 HMI-evidence card: `private/releases/pcm4-wireless-release-2026-12-16/cn-a12-hmi-evidence/pcm4-cn-k0816-mu0815-carplay-full-r2-a12-hmi-evidence-sd.zip`, built by `wireless-us/package_cn_a12.py` from the A10 card. The daemon, SI and receiver are the same as A10.
  - The hooked classes are emitted as major 48.
  - `CnSmiProbe` logs `smi probe class loaded enabled=… vm=…` unconditionally.
  - `manage.sh` runs `chmod 755 "$root"` on every action.
  - Evidence adds the flag and directory modes, `pidin user` for J9/lsd, and whether the Alt Screen add-on's own `/tmp` files exist.
  - Build tree: `home:~/dev/pcm4-qnx-toolchain/pcm4-cn-a12`.
  - The card also carries `wireless-us/hmi/CnWirelessFix.java`, a port of the Audi MHI2Q `TransportDevicePolicy` transition fixes. It applies only to devices SI published with connectionType WLAN and a CarPlay method. Stock CN `TMDeviceControl` moves to `ActivatingSubsystem`, and so to `CarPlayDSIManager.activate` and `startService`, only when CONNECTED arrives in `ReadyForConnect` or `Connecting`. The fix:
    - holds a CONNECTED or STARTED dropped during discovery and replays it on entering `ReadyForConnect`;
    - replays CONNECTED before a STARTED that arrives in `ReadyForConnect`;
    - lets `ReadyForConnect.activate` resume a live SI session instead of `Connecting`;
    - suppresses the new-device popup, which the user reported appearing sometimes. Closing it, or choosing native, calls `deactivateDevice()`;
    - routes `AutomaticDeviceActivator`'s `deactivateDevice()` calls (the already-active and last-mode paths) through a wireless skip. `deactivateDevice()` sends DSI `disconnectDevice` to SI.
  - It also logs `dsiAvailable`/`dsiUnavailable` and `updateDSIState`. `CarPlayDSIManager.activate` queues `StartService` only once the CarPlay DSI from `dio_manager` is available.
  - Patched classes (12, all major 48): the original 7, plus `NewDeviceHMIHandler`, `AutomaticDeviceActivator$EventListener`, `AutomaticDeviceActivator$LastModeTracker`, `AbstractDSISmartphoneManager` and `SmartphoneManager`.
  - Card sha256 `ae448433ce6391675c774479bd0c1a7fe56f2fb852f8b83e817836b23d1d4b27`.
- **log_A12 (A12 card).**
  - The HMI fix worked:
    - the device was published as WLAN CarPlay;
    - the popup was suppressed;
    - `CarPlay DSI available` arrived 3 s before CONNECTED;
    - CONNECTED was received in `ReadyForConnect`, which entered `ActivatingSubsystem`;
    - `CarPlayDSIManager.activate` ran and `updateDSIState true` queued StartService.
  - DIO then:
    - created the AirPlay server (status 0) and registered Bonjour;
    - reached `local-info` at 617 ms;
    - stayed at `receiver-hook` until the daemon's 12 s deadline.
  - The HMI's ActivatingSubsystem timed out after 10 s, with no STARTED.
- **Cause: no AAC decoder on CN.** The wireless `/info` rewrite (`hook/wireless/advertisement.c`) requires AAC. Our AAC decoder (`hook/audio/aac_bridge.c`) resolves Cinemo (`libNmeSDK.so`) through `dlsym`. That is the Audi MHI2Q DIO layout. The CN K0816 app images (variants 50 and 70) contain no Cinemo or NmeSDK library and no `armle/usr/lib/cinemo` plugin directory. Neither the CN nor the US MU1476 `dio_manager` links Cinemo. So the first `/info` set `advertisement_failed`, and `carplay_wireless_receiver_ready()` stayed false.
- **A13 (`wireless-us/package_cn_a13.py`, patch `wireless-us/cn-a13-aac-fallback.patch`).**
  - Without AAC, `/info` advertises voice (Opus) only and omits type 102, instead of failing.
  - `[dio-advert]` lines in the SI log give every `/info` decision and any rejected audio SETUP.
  - `cn-crash-evidence.sh` keeps those lines and a redacted tail of `/tmp/carplay_hook.log`.
  - Build tree: `home:~/dev/pcm4-qnx-toolchain/pcm4-cn-a13/hook`, a copy of the A8 tree. Build command: `sudo -n env HOOK_AUDIO=0 bash ./scripts/build_hook_wireless.sh`. An unchanged rebuild differs from A8 only in the build stamp.
  - Hook sha256 `051da3e7812e478e2ea64798f5082aa44fb6469cf125cc5128b61c967ca4ca95`.
  - Card `private/releases/pcm4-wireless-release-2026-12-16/cn-a13-aac-fallback/pcm4-cn-k0816-mu0815-carplay-full-r2-a13-aac-fallback-sd.zip`, sha256 `2ca324c17508d8d11d9a03647e6eaf73eb3d3a717b9f8f7dabbc00b61caf182f`.
  - Music over wireless needs a PCM4 AAC decoder; A14 addresses this.
- **A14 (`wireless-us/package_cn_a14.py`, patch `wireless-us/cn-a14-nvmedia-aac.patch`, built on the A13 card). Not yet car-tested.**
  - **AAC through the PCM's own decoder.** The decoder is `/mnt/app/root/lib-target/libnvmedia_audio.so` (NVIDIA NvMedia). The stock Android Auto receiver `eso/bin/apps/gal` uses it through `gal::CNvMediaAudioDecoder`. Its only extra dependency, `libnvos.so`, is already mapped in dio_manager.
  - **ABI, recovered from the library and from gal's call sites:**
    - `Create(4)`: codec 4 is AAC.
    - `ConfigSet(h, cfg)`: `cfg` is a 100-byte zeroed struct. Set +40 object type 2, +44 = 64 (as gal sets it), +48 sampling index, +64 channel config. Leave +96 at 0 for raw access units (no ADTS).
    - `Decode(h, in, &inBytes, out, &outBytes, NULL)`: `outBytes` capacity must be at least 49152. Decodes one AU per call.
    - `Flush` needs a following `ConfigSet`. Then `Destroy`.
  - **New file `hook/wireless/nvmedia_aac.c`.** `audio_codec.c` falls back to it when Cinemo is absent. Each decoder first decodes one silent stereo AU (`21 10 04 60 8c 1c`, from ffmpeg) to prove the library and learn the sample width. AAC (type 102) is advertised only after that passes. Otherwise the A13 voice-only fallback stays.
  - **SI log lines:** `[dio-aac] … nvmedia AAC-LC ready rate=… bytesPerSample=…`, or a failure reason.
  - **HMI:** `CnWirelessFix.activationTimeout` raises the ActivatingSubsystem timeout from 10 s to 30 s, for WLAN CarPlay only. The HMI log shows `activation timeout 10000 -> 30000 ms for wireless CarPlay`. The daemon's 12 s readiness deadline is unchanged.
  - **Build trees:** `home:~/dev/pcm4-qnx-toolchain/pcm4-cn-a14/{hook,hmi,re}`.
  - **Hashes:**
    - hook sha256 `cde580a0b84366178ac94b37a1fb3728f62deb965fb6332dcbbeb40c181041c3`;
    - stage6 jar `ad82f1fc830804886a92ae0e17b90e0591b35ad9399cd82319a27194a1a3fefe`;
    - stage7 jar `9147969bc552d7ff085e8ab21bec5fe53fad39750c364e14951b8465248bd0d1`.
  - **Card:** `private/releases/pcm4-wireless-release-2026-12-16/cn-a14-nvmedia-aac/pcm4-cn-k0816-mu0815-carplay-full-r2-a14-nvmedia-aac-sd.zip`, sha256 `6c76862222374300cc00321b41b5bbaf1b956aa74192677d75af02442e7c536b`.
  - `cn-crash-evidence.sh` also keeps the `[dio-aac]` lines.
  - **Gates passed:** gem_gate, test_combined_cn, test_cn_saved, and the static hook audit.
- Previous external returns and modified v18/v24 packages are comparison evidence. Build from the maintained regional baseline and exact source snapshots. Do not infer a live installed hash solely from payload copies found on a returned card.

## Firmware and implementation map

| Area | Where to work and what to preserve |
| --- | --- |
| US wired and wireless reference | `MHI2_US_POG11_K5186_1`, MU1476. `profiles/pcm4-mu1476-display.json`, `docs/US_MU1476_WIRELESS_DEPLOYMENT.md` and `private/analysis/PCM4_US_MU1476_WIRELESS_PORT.md`. |
| CN wired and wireless | `MHI2_CN_POG11_K0816`, MU0815. The reported P0815 or hardware revision 053 is insufficient to qualify a file. Match the exact factory and permitted patched identities. A verified CN P/K1302 firmware image is still absent from the port inputs. See `docs/CN_K0816_MU0815_PORT.md` and `private/analysis/cn-k0816/wireless-stock/`. |
| EU wired | `MHI2_ER_POG11_K5126_1`, MU1394. The four reviewed Java class identities match US, but native DIO, receiver and NvSS identities are EU-specific. The 49 reviewed NvSS display words and import map match US. See `docs/EU_K5126_MU1394_WIRED_PORT.md`. |
| Shared code and profiles | Wired adaptation lives in `native/pcm4_airplay_hook.c`, `native/pcm4_projection_runtime.c` and the region's manifest/profile. Each exact build still requires audited entry instructions, stock launcher and patched identities, and ABI/ownership checks. Identical AirPlay version strings establish neither addresses nor DIO layout. The next firmware port can share implementation with a verified address/layout profile. |
| CN native wireless differences | The CN SI FakeConnect listener field is at +0x14, its DIO manager allocation is 0x310, and its GPS callback receives a native string. Review the stock `dio_manager`, `smartphone_integrator`, `btstack`, `libairplay.so`, and framework libraries against both MMX application image slots. Preserve the exact SI/DIO ownership checks and native thunk adjustments. |
| HMI and locality | Stock JXE stays on the PCM. The add-on JAR carries patched OEM classes and the optional CAR settings page. Build from exact regional class inputs with UTF-8 source and Java 1.4 class targets for J9. OEM HMI locale takes precedence over JVM locale. The localized EU release covers German, French, Italian and Spanish, alongside Simplified/Traditional Chinese and English fallback. Verify initial CarPlay row geometry and Back/reopen. |
| Build and packaging | Cross-build on authorized `home` only. QNX 6.5 ARMv7 GCC 8.5 and the Rust QNX toolchain are pinned. Local work is archive assembly, source inspection and native host fixtures. `wireless-us/` holds the shell, packaging scripts and patches layered over the donor sources. `stage6/`, `stage7/`, `integration/`, `gem/` and `tools/` own wired deployment and evidence. |
| Recovery files | The combined backup exports verified wired originals and manifest plus wireless factory services. Wired replaces the exact DIO launcher, installs the CarPlay hook/renderer and add-on JAR, and changes the wired HMI startup hook as listed in the regional manifest. Wireless stages the SI and Bluetooth dispatchers, matched native payloads and boot/runtime configuration. A saved-PF card additionally manages four saved firewall profiles. Read the installation manifest for the exact card before comparing or restoring PCM files. |

The firmware exporter uses `gem/export-firmware.sh`, the HMI target lists in `gem/` and `tools/identify_pcm4_hmi_classes.py`. Collect both factory and installed copies where available, identify the JXE and target Java classes, and record original hashes before porting. Export and inspect the DIO, AirPlay, SI, Bluetooth and hotspot dependencies before qualifying wireless for a new train.

## Wireless startup and ownership

The saved CN radio baseline is the Marvell SDIO 8787 path. The firmware has `uap0` management IE support via `uaputl sys_cfg_custom_ie`. The US baseline documents the driver-reported slot capacity and 16-entry fallback. A fallback count is not an on-car slot inventory, and SDIO transport capabilities are separate from over-the-air throughput. Preserve the stock driver's regulatory settings and verify actual channel, IE readback, association and media. Earlier CN logs show channel 1 and TX power remaining 8 dBm despite an 18 dBm request. See `private/analysis/PCM4_US_MU1476_WIRELESS_BASELINE.md`.

1. GEM verifies the SD payload and exact stock or known wired variants, backs up originals, and stages the one-boot trial. On the parked PCM, restart into the trial. Stock AP visibility can exist during a wired-only boot. Check `trial.consumed`, `active`, runtime PID and service identity before interpreting the phone screen.
2. Runtime waits for usable `uaputl.cfg`, controller identity and the HMI startup flag. It validates DIO/iAP2 configuration and starts mDNS plus the daemon. CN has no Audi Java settings service at `127.0.0.1:19811`. CN uses SI policy and its HMI callback. The missing `iap2.accessoryIdentification.displayName` can trigger the checked Porsche identity fallback. This field controls presentation and identity configuration. It has no causal link to the GPS crash.
3. Bluetooth graft provides SDP and RFCOMM. iAP2 authenticates and replies to `0x5702` with Wi-Fi credentials in `0x5703`. Device capability, wireless availability, receipt of credentials and actual Wi-Fi association are separate milestones. A visible AP or Bluetooth pair is early evidence.
4. SI owns the CarPlay child, link/device/session and USB arbitration. The native Porsche HMI `startService` configures dimensions, physical size, HID and resource modes before starting the stock receiver. CN bridge waits for transport setup, receiver/property handoff, AirPlay listener/Bonjour, and local `/info` before READY. The daemon then rechecks the same SI owner before sending iAP2 `StartSession` (0x4301). Phone pairing/control and AirPlay media follow over Wi-Fi. An ASI native state event can occur earlier.
5. After an unsuccessful START, cancel and remove the same bound SI session. Track native app, device, retained PID and liveness. Wait for SI idle and prior child exit before resuming a new offer. Preserve active Wi-Fi media when only Bluetooth disconnects. Let the native owner arbitrate wired preemption and never force a second receiver into the slot.

**A8 fix.** The old wrapper shared a 12-second deadline across SI polling, bridge START and confirmation. One bridge call could loop through 60 checks, with a receive timeout of up to three seconds on each local HTTP read. CN now uses one readiness pass per START request and a 750 ms local HTTP read budget. It logs the first blocked phase and separates child discovery, receiver readiness and a final two-second SI ownership check. The public Audi MHI2Q implementation has the same SI-owned stock receiver model, also leaves first start to HMI and has the older bridge loop. Audi SI likewise waits for idle and child exit. PCM adds its own child/layout adaptations, timed readiness and an installer receipt from verified media. [Audi bridge source](https://github.com/luka-dev/mib2q-carplay-rgi/blob/main/wireless/receiver_bridge/bridge.c) · [Audi SI controller](https://github.com/luka-dev/mib2q-carplay-rgi/blob/main/wireless/si/si_controller.c)

The phase split does not establish which exact wait consumed A8's 12 seconds. A8's child was already visible after 14 ms and reached transport setup. The missing evidence is the state between native `startService`, the property/Bonjour/`/info` checks, the bridge acknowledgement and the final SI snapshot. Use the new timing lines to localize it. The new reconnect replay holds the current RFCOMM offer past the 12-second cleanup warning and sends START once SI releases the previous owner. The promotion gate uses live Streaming from the bound receiver plus matching runtime, daemon and child PIDs, and compares the same receipt before and after firewall checks. It rejects the older legacy ASI-state receipt for this card.

## On-car testing record

The raw historical archives live under `private/vehicle-diagnostics/`, the conversation attachment store and operator downloads. Start from the matching card/action and use the report indexes below. PCM clocks often start at the epoch. Correlate complete boot logs, uptime, PIDs, link/epoch and archive hashes. Hash decompressed cores to distinguish newly captured faults from copies left on the unit. A successful install or ready flag alone does not establish center-screen or cluster output.

| Evidence | Established result and remaining question |
| --- | --- |
| October US GEM and shell tests | An AIO log reported GEM activation without live menu/readback. Some early actions never created logs. QNX lacked expected external utilities and evidence showed the `/tmp`→`/dev/shmem` constraints and failing cross-filesystem rename. SD1 and real `/ramdisk/var/run` are distinct. Revalidate card remount and log writes. See `docs/research/PCM4_ON_CAR_TEST_AUDIT_20261214.md` and `docs/research/PCM4_WIRELESS_QNX_SHELL_AUDIT_20261214.md`. |
| October/November wired Alt Screen runs | Open listener without phone connection, successful workers with blank cluster, J9 loader/UI faults, source video without renderer launch, flicker/delayed takeover, and renderer activity with HMI readiness withdrawn were observed in separate runs. These represent different failure boundaries. Source frames, renderer health and HMI context/readiness must all be collected. The historical health and reviews are indexed in the on-car audit. |
| December wired v0.4 / v0.4.2 | CN old installer reached PASS then failed removing a lock and blocked retry. Backup export completed. v0.4.2 fixes cleanup and passes offline gates for the three regions. On-car v0.4.2 install, reopen and display should still be tested. EU Google Maps directions are a user report without a matching EU evidence bundle. Compare Apple Maps and Google Maps in the same cluster page and Combined/Instructions-only modes. Stock Porsche turn instructions are a separate native route from the phone-rendered Alt Screen. |
| Modified CN return 1 | GEM staging and service restoration were logged with a missing `date` diagnostic. Runtime waited for hotspot/BT address, produced configuration, then stopped at PF open. The empty standalone snapshot had no command status/timing. No on-car wireless session was shown. See `docs/research/PCM4_MODIFIED_CN_WIRELESS_RETURN_20261214.md`. |
| Modified CN return 2 and v18 | Runtime root read 100 rules initially without the CarPlay attachment, then reattached and read 16 expected anchor rules. mDNS and the HMI gate came up. The 75-second wait was for the car's Internet uplink, not DIO startup. The log proceeded in local mode on `0x8022`, with no phone session in that return. v18 supplied a working-PF reference and a separate accessory identity approach. Compare behavior without importing unrelated identity changes. See `docs/research/PCM4_MODIFIED_CN_WIRELESS_RETURN_2_20261214.md`. |
| v24 and earlier PF returns | The low-priority modified return shows root capture, successful syntax preflight and `DIOCXCOMMIT: Resource busy` during the live write, followed by wired fallback. That is a write failure. The C8C3 returns show two other failures. The temporary card rejected root safeguard validation and chose wired, while the saved card hit QNX `@: parameter not set` on the zero-argument root read and then lost the stderr scratch file. Neither runtime reached Bluetooth. Capture stdout, stderr, exit status and timing for root and anchor independently. Promotion requires matching live rules even if trial startup warns and continues. |
| A1 | Saved-mode early read could not verify the anchor attachment, and the runtime/socket were absent. An AP sighting alone would not establish a wireless launch. |
| A2 | Early PF reads were empty and warned. Later runtime proceeded through identity fallback, root/anchor reads, mDNS, bridge and HMI readiness. The old daemon waited for the Audi settings port. No authenticated RFCOMM appears in the collected tail. |
| A3 | Runtime again advanced after early readback warnings and verified the CN fallback identity. The user reported phone association/Bluetooth already present, but the captured runtime shows no CarPlay bootstrap or receiver START and exits normally. The report and captured process milestones are separate evidence. |
| A4 | iAP2 authenticated, sent credentials and received a wireless offer. START failed on SI child replacement. The tester reported the prompt after a PCM system restart and a CarPlay Ultra label. A manual restart or BT disconnect changes the trigger, and the label alone does not prove a different receiver or media success. |
| A5 | Multiple runs covered reconnects and pending sessions. Captured authentication and credentials precede START failing on a changed child. Later links could negotiate again with the old SI generation still occupying cleanup. Correlate generation 1 and generation 3 separately and preserve the single-owner rule. |
| A6 | The original and one replacement DIO child faulted on thread 15 at the same PC. Bridge reset and Broken pipe were effects of the crash before READY. The identity fallback passed; the JSON message was not a fatal startup failure. |
| A7 | Six unique decompressed DIO cores identify the CN GPS callback's wrong hidden-result ABI. The native `UnicodeString8::utf8()` expects result storage in r0 and source in r1, which was zero in the crash. Guarded raw NMEA access avoids the call. Independent CN hook-stack audit found additional ignored scalar/pointer return declarations and unresolved ownership/provider paths. See `docs/research/PCM4_CN_HOOK_ABI_AUDIT.md`. |
| A8 | Saved PF root and anchor returned status 0 and expected contents. RFCOMM generation 1 authenticated and SI child 6377595 reached transport setup. Deadline fired before daemon READY. Generation 3 was deferred during retained SI cleanup. Four core hashes match A7 and there is no fresh captured DIO core. GPS layout check fell back to forwarding disabled. A legacy SI receipt appeared despite failed admission, which exposed the old install gate. |

The raw A1/A2 returns are `1-A1.zip` and `1-A2.zip` in the conversation attachment store. A3–A8 are `/Users/zhangchengyu/Downloads/log_A3.zip` through `/Users/zhangchengyu/Downloads/log_A8.zip`. More detailed evidence for the C8C3 returns, v18 and the two modified returns is indexed by `PCM4_CN_WIRELESS_DISCOVERY_AUDIT_20261214.md` and the two modified-return reports under `docs/research/`. The historical wired audit links the exact original returns by menu/stage. Keep Wi-Fi association, Bonjour advertising, iAP2 offer, READY, session acceptance and visible projection in separate fields.

## Required regression gates

| When | Gate and expected coverage |
| --- | --- |
| Every regional payload | Verify train, exact stock and supported pre-existing alt-screen hashes, output checksums, payload manifests, target paths, recovery copies, and file permissions. Reject unknown modified files and corrupted input or recovery. For shared profile changes, rerun the gate for every claimed region. Keep the stock and both supported old/current wired upgrade paths. |
| Changes to ARM hooks | `python3 tests/test_pcm4_hook_audit.py` and `python3 tools/validate_pcm4_hooks.py --library "$stock_airplay" --expected-hash "$reviewed_sha"`. Confirm seven wired entries, 28 dependencies and four crypto addresses on exact library. Inspect register/stack/hidden returns and virtual adjustments at real callers. Preserve the eight wireless bridge interposers, exact exports, QNX imports, zero emutls and compiler-only constructors. On `home`, run `tools/check_qnx_target.py` with the target's reference libraries. For shared display changes run `tools/audit_mu1476_display.py` with the reviewed profile and compare EU/CN separately. |
| Native wired/runtime changes | Run the native checks below. Include decode, partial/malformed frames, reconnect, display and context ownership, idle/reset and supervisor cleanup. HMI tests cover exact OEM class identity and linkage, Java 1.4 class targets, locale fallback, settings persistence/selection and row layout on page reopen. |
| Wireless daemon and native SI | Run donor daemon `cargo test --locked --features local-only-without-uplink --lib` on `home`. Run the stock-image DIO fingerprint and negative guards, SI controller/replacement tests, SI state and stale-message fixtures, Bluetooth relocation/ownership guards, exact AirPlay profile guards and receiver media readiness checks. Replay authentication/credentials/offer, PID replacement, START timeout, SI drain past 12 seconds, reconnect, stale generations, active media across BT loss and USB preemption. Native replay exercises wire and state sequencing. Physical MFi, association, native HMI dispatch and projection are separate vehicle tests. |
| Every SD ZIP, even shell-only repacks | Run `python3 wireless-us/gem_gate.py "$archive"` for wireless. It checks shell syntax/known QNX constructs, GEM wrapper wiring, bounded launch and Test/Reset/Install/status logging. Use the corresponding wired package verifier for wired-only archives. Test with actual target command availability. Guard `unset LD_PRELOAD` under `set -eu`, use a proven helper for log stamps, and avoid assuming GNU utilities. |
| Combined and PF workflows | Run the combined install fixture and the correct temporary/saved PF fixtures below. Include stock wired install, old-JAR upgrade, backup, wireless interlock, one-boot trial, refusal with no active media, PF empty/error/malformed readback, rollback on failed promotion, factory profiles and byte-exact reset. Confirm the selected menu actually invokes the shipped scripts. |
| Evidence collection | Confirm SD1 log creation, separate root/anchor readback artifacts, status and stderr, runtime/bridge timing, receipt identity, active PID/backtrace/map and core provenance. Verify early errors appear in per-action logs instead of leaving GEM at an unexplained ellipsis. |

```sh
sh tools/test_pcm4_ready.sh
sh tools/test_pcm4_projection.sh
sh tools/test_pcm4_native.sh
sh tools/test_pcm4_runtime.sh
sh tools/test_controlled_kit.sh
sh stage6/tools/test-native.sh
python3 -m unittest discover -s tests -p 'test_pcm4_hmi_reader.py'
python3 stage6/tests/test_complete_install.py
python3 wireless-us/gem_gate.py "$archive"
python3 wireless-us/test_combined_cn.py "$archive" "$cn_firmware_root" "$cn_stock_dir" "$older_jar"
python3 wireless-us/test_cn_saved.py "$known_temporary_card" "$cn_saved_card" "$cn_stock_dir"
python3 wireless-us/test_cn_firewall.py "$cn_temporary_or_hybrid_card" "$cn_stock_dir"
```

For the combined fixture, use `private/analysis/cn-k0816` as the firmware root and the recognized Stage7 JAR extracted from the CN v0.4.2 wired archive as the older add-on. Use a known temporary-only card for the first `test_cn_saved.py` input. The December 14 CN `runtime-firewall-qnx-shell` archive is such a reference. The combined and wired installer suites require the private fixture files. Socket tests need local Unix socket access. When shells run on the head unit, match the actual QNX PATH and the SD and MMX execution zones.

For A8 specifically, `wireless-us/cn-a8-daemon.patch` and `cn-a8-bridge.patch` layer onto the previous A7 timing + GPS source, with the exact isolated build at `home:~/dev/pcm4-qnx-toolchain/pcm4-cn-a8.JjdVlZ`. `package_cn_crash_evidence.py --admission-fix` assembles the two verified ARM binaries and updates the manifests. The final ZIP passed the GEM syntax and launch gate, saved-PF promotion and recovery fixture, combined backup and wired upgrade/interlock fixture, and checksum verification. The 171 native daemon tests passed, including the late cleanup replay, and the eight wired-hook static tests passed. The wire-level race, GPS guard result and actual iPhone media still require the vehicle.

## Next parked test and recovery

Use the matching old card to reset any staged candidate and restart. Retain the wired Alt Screen configuration and backup. Extract the new ZIP to SD1 root with `esd/`, `pcm4-wireless/` and `pcm4-tests/` at that level. Stage Test, restart PCM and try with USB unplugged, unlocked iPhone, Bluetooth and Wi-Fi on. Capture cold-boot prompt and center-screen operation. Repeat one reconnect and exercise native wired switching only once wireless media is established. Collect while stalled, before a reboot. Try permanent install only with live wireless CarPlay and passing firewall verification. Reset with the matching card, restart PCM and verify known wired CarPlay and the cluster.

Evidence is under `pcm4-tests/logs/` on SD1, especially the newest `wireless-evidence-*/`. In order, inspect `preflight.txt`, `state.txt`, PF root/anchor status and stderr, `bluetooth-graft.txt`, `runtime-tail.txt`, `native-crash/receiver-timing.txt` and `receiver-slog.txt`. Report the first absent milestone, the complete chronology of any phone prompt, and the card filename/checksum. For wired display issues use source/renderer/HMI health and record the physical cluster page and navigation app. Keep successful projections, unsuccessful reboots and evidence copied from a prior boot distinct.
