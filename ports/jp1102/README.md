# Experimental PCM 4.1 Panamera 971 port for JP POG24 MU1102

**Host tests only.** This source patch includes no selector entry, vendor binary, boot configuration or recovery package. Keep it out of the supported firmware list until bench and vehicle tests are available.

The inputs are from `MHI2_JP_POG24_P1102`, HW 055. The original `lsd.jxe`, the converted class set and each class used by the patch tools are pinned separately. Build from the owner's export. Keep all vendor files and generated jars outside the checkout.

## Design and scope

* The exact JP smartphone integrator uses the MU1394 layout checks. The JP DIO loader input has a separate identity. The AirPlay and NvSS identities match the EU reference. Each of the four stock JP packet filter files differs from that reference. No network or installer defaults have been imported.
* The HMI build adapts the existing host patchers to the JP JXE, including the three outer-class accessors, inherited disconnect handling, route abort, auto-zoom constant 5955, and the display manager inherited by PGen2. The JP page uses a single guarded factory return for CarScreenBag1.carSettings (600166 on terminal 0). It does not change the CL15 variant, global key dispatch or the OEM partial popup.
* The page uses the native PGen2 two-line menu, lock checking, right-hand-drive title controls, and the upstream settings, pairing, localized strings and version records. It retains the JP vehicle graphic and fixes the display to 971. The 958 crop and G11 cockpit preview do not apply here. The settings worker posts redraws to the HMI dispatcher. The component mapping in resources/hmi_startup.json pins MyScreen to 54, CAR to 7 and TerminalMode to 43. The guard selects the JP MyScreen target when entering settings from CAR.
* JPPageTest loads the owner-derived factory and widgets. It replaces service interfaces and redirects file paths in a temporary copy of the test jar. The host fixture supplies the screen debug flag and label connection state without starting a renderer. It exercises the entry, stored settings, pairing, picker, touch and key callbacks. It cannot verify graphical output, timing, physical focus or touch targeting on a vehicle.
* The 971 geometry and initial map behavior are based on [zer0belisk's 971 port](https://github.com/zer0belisk/porsche-971-carplay-cluster-hud/tree/48337a82bd7e3c90720ca8cef7b20441cb434704/hook) and [scene findings](https://github.com/zer0belisk/porsche-971-carplay-cluster-hud/blob/48337a82bd7e3c90720ca8cef7b20441cb434704/docs/FINDINGS.md). A separate JP profile requests 1200 × 720 at 30 fps for an 800 × 480 panel. The provisional full safe area is 15,15 + 1170 × 570. Output 1 and layer 58 still need JP hardware verification.
* The bridge defaults to off. Only the test property `pcm4.cluster.context=900` is accepted. The test alias preserves factory contexts 72 and 76. Context 72 on terminal 1 is the only eligible map page. The bridge stops on collision or a mismatch of the expected 72 → 33 and 76 → 58 arrays. DSI acceptance of alias 900 and shared layer ownership remain unverified.
* Map-only can start via initialURL and keep the stock suggestUI reply. The command state accepts zoom without claiming a showUI acknowledgment, and discards previous scene intent across sessions. The `PCM4_STAGE6_DB` build selects map-only or dynamic card layouts by the saved settings. `PCM4_JP_DYNAMIC_SCENES` selects the upstream scene path for comparative tests. All three modes have host tests. The JP profile ignores the 958 crop preset.
* During a phone route, the JP adapter handles the PGen2 route-abort callback and clears the arrival display after about 15 seconds. The wireless turn guidance path stays separate from map video. This port leaves the factory USB guidance service alone. It does not introduce a wired arrow experiment or HUD fallback.

## Integration boundaries

Build the JP profile explicitly with `-include native/profiles/jp1102.h` for the renderer and receiver. Use the same profile at both ends. The JP startup protocol waits for an output-ready byte before forwarding video. The wireless zoom worker polls more frequently during a burst while keeping consecutive commands at least 40 ms apart. The advertised 30 fps is a request. Actual delivery depends on the phone and renderer.

The CAR page and radio service communicate through the JP session interface described below. Without that daemon, wireless controls are unavailable. The regional profile does not select firmware at boot or install anything. Do not reuse another region's network configuration. The branch does not provide launcher scripts, owner exports or recovery media.

## JP phone management

The second row in CarPlay settings opens a PGen2 list from the existing DSIBluetooth trusted-device callback. Only a volatile snapshot is used. Name collisions and list reorder do not select another device. Confirmation is required before sending one native requestRemoveAuthentication. A live WLAN TMDeviceControl must match the current receiver before deactivation. Existing USB and telephone controls stay with the factory manager.

Build the JP daemon with PCM4_JP_DEVICES=1 in its build environment. This selects the RAM mailbox for targeted taps. The only new persistent setting is wireless_policy.jp-priority next to the existing policy. It reorders eligible peers and cannot add a phone. Recheck actual JVM file access, DSI service state, session address order, standby and reconnect on the target. Host tests use a mock Bluetooth service and fake TM control.

## Reproduce the host checks

Tested on macOS arm64 with Clang, Python 3.12 and Java 8. Run from the repository root. Choose a private directory outside the repository for `JP1102_LAB`. Set `EXPORT_DIR` to a single JP collector export. A full JDK 8 can be provided via `JDK8_HOME`.

The following local inputs are required.

| Relative path in the lab | Source |
| --- | --- |
| `.tools/jxe2jar` | [jxe2jar at 9eeb45b](https://github.com/luka-dev/jxe2jar/tree/9eeb45bbf14bf8afe3452c7be96a4d1f0206a286), including ASM and OSGi dependencies |
| `.tools/asm-util-9.7.jar` | ASM util 9.7 from Maven Central, SHA-256 `37a6414d36641973f1af104937c95d6d921b2ddb4d612c66c5a9f2b13fc14211` |
| `.tools/rgi` | [mib2q-carplay-rgi at a76f469](https://github.com/luka-dev/mib2q-carplay-rgi/tree/a76f46935a3047b9b3c1928cd58731a80218fbf7) for the optional loopback test |
| `.tools/si_protocol.h` | `wireless/si/si_protocol.h` from the same RGI commit |

```sh
export JP1102_LAB EXPORT_DIR
export JP1102_JXE="$EXPORT_DIR/lsd.jxe"
python3 -B ports/jp1102/build_hmi.py
python3 -B ports/jp1102/test_hmi.py
python3 -B ports/jp1102/test_native.py "$EXPORT_DIR" "$JP1102_LAB/.tools" --loopback
```

Run the Java and native suites sequentially. Both use local TCP port 19810. The pair-window fixture uses a private scratch directory in place of vehicle paths. Two upstream test messages still say CN because they describe the original test suite. The JP hash checks establish the actual input.

The generated Java 1.4 test jar includes vendor code. Keep it private. The native checks use the real JP input files as data, fake CoreFoundation and NvSS implementations, and host tests for DIO, iAP2, SI, and vehicle data. They do not validate QNX execution, a WLAN connection, Siri, physical controls, independent cluster and HUD rendering, cold boot or recovery. Do not deploy the lab files.
