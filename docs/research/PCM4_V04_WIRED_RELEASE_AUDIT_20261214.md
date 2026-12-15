# PCM4 v0.4 wired release audit

Reviewed the seven archived CN, EU and US wired Alt Screen ZIPs from v0.4.0
through v0.4.2 against the December CN wired feedback, the separate modified
CN wireless return, and the earlier QNX shell, recovery and display captures.

## v0.4.2 wired release verification

The archived CN, EU and US v0.4.2 ZIPs passed ZIP CRC, external and internal
SHA-256 checks, Stage6 and Stage7 manifest checks, and regional stock-identity
checks. The host replay used the shipped GEM wrappers and dispatcher against
copies of the matching firmware. It verified the SD write retry, the entry
and result logs, both install options, backup from stock and from an installed
unit, upgrade from an earlier known CAR-page overlay, and preference retention.
Wrong firmware inputs, unknown modifications, and corrupted backups were
refused. The installer released its lock with `rmdir` unavailable and restored
the original launchers byte for byte.

The Java 8 widget fixture ran against each archived v0.4.2 Stage7 JAR. It
passed entry, scrolling, Back, re-entry without overlapping rows, checkbox
state, and asynchronous setting saves. All three passed English and
Simplified/Traditional Chinese checks. EU also passed German, French, Italian
and Spanish checks. The fixture models the widget behavior. Actual PCM
rendering, USB projection and Google Maps cluster pixels still need on-car
verification.

| Finding | Release impact |
| --- | --- |
| CN installer reported PASS, then the next GEM action stopped at the lock. | The feedback card contains the older combined installer and the same wired payload manifests as CN v0.4.0. Its first action completed the wired install and exported recovery files, then failed because QNX could not execute `rmdir`. The retry returned 2 because the lock directory still existed. All three original v0.4.0 cards and the EU v0.4.1 card ship the same cleanup call. The three v0.4.2 cards use `rm -rf "$lock"` after acquiring the lock. A lock left by an older run still requires a full PCM restart. |
| The modified wireless card called missing `date` and later reported `cn-firewall open FAILED`. | The shipped wired GEM dispatcher uses `pcm4tools.exe stamp`. The remaining `date` call in `complete.sh` is in the host test branch. The seven wired ZIPs carry no wireless installer or PF profiles, and their project shell scripts have no `cmp`, `printf` or `tr` dependency. The PF failure, Bluetooth/hotspot checks and wireless session requirement apply to the separate wireless cards. |
| The earlier shared-memory probe failed to rename a marker. | The v0.4.2 installer lock uses `/ramdisk/var/run`. The CN on-car mount list confirms that `/ramdisk` is a QNX4 filesystem and `/tmp` points to `/dev/shmem`. The modified return confirms those locations on CN. Live filesystem and restart behavior still need to be observed on the matching PCM. |
| Stock recovery and earlier Alt Screen installs need exact identities. | The packaged manifests and allowlists agree on stock and patched launchers and shipped addon files. The release checks verify actual file hashes. Known older layouts can upgrade using verified originals. Unknown files or damaged originals are refused. The v0.4.2 install and stock-restore actions also refuse while a wireless overlay is staged. Reset from the corresponding wireless card and fully restart PCM before using the wired installer after a wireless trial. |
| HMI context 72 with readiness false, missing cluster output, and second-open overlap. | The released Stage7 classes contain the full row relayout on entry, and the archived Java fixture covers re-entry after scrolling. All v0.4.2 cards carry their predecessor's Stage6 and Stage7 payloads byte for byte. CN and US carry English and Simplified/Traditional Chinese. EU carries the v0.4.1 German, French, Italian and Spanish translations in addition to those languages. The screen reports from older and modified builds do not validate the exact wired release on the car. Check visible center-screen output and cluster output separately after reboot, then scroll, exit and reopen CAR settings. |
| Older EU checksums and filename disagree. | The v0.4.0 checksum list gives the EU archive the digest of the later v0.4.1 archive. The actual v0.4.0 digest is `6da0cd593fbdfdbe0d42943f1cfc244c6a84e0f3deaf2b5b03b614ef04af9e41` and agrees with the original release-check copy. The EU v0.4.1 ZIP's on-disk name says v0.4.0, though its build record says v0.4.1 and its bytes match the correctly named build output and listed digest `2edb4e81935506e49464ee7acef34e5a35a9f01c9582579839a69a65e29713e3`. All three v0.4.2 filenames and outer checksums match. |

All seven ZIPs passed CRC, internal SHA-256, Stage6/7 payload manifest and
known-variant checks. All five files in the returned CN recovery export
matched its recovery manifest. The isolated host installer fixture passed
for each v0.4.2 ZIP using its archived stock firmware files. It exercised
backup from stock and from an installed unit, both install choices, known
prior Java overlays, invalid identity and corrupt backup refusal, lock
release, and byte-for-byte launcher restoration.

For each region, v0.4.2 changed only the wired
`complete.sh` installer, install documentation, build record and checksum
file relative to its source archive. The v0.4.2 bundles retain **Collect
diagnostic logs** in GEM. It records HMI, renderer, process and installed
identity evidence under `pcm4-tests/logs/`. The launchers also write
`pcm4-tests/entry-stage7-install-all.txt` and a per-action log. Use the current
boot and action when reading those files because PCM log timestamps can start
at the epoch.

The [v0.4.2 wired ZIPs](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/tag/v0.4.2) are the wired cards
with the lock cleanup fix. The December CN feedback establishes the old
cleanup failure and the backup export. Actual on-car v0.4.2 install, post-reboot
USB projection, cluster readiness and CAR-page reopen remain unverified.

## EU MU1394 Google Maps cluster report

The report says turn instructions were absent with Google Maps. The available
returned logs contain no matching EU route capture, so the selected mode,
iPhone software versions and exact cluster page are unknown.

The EU v0.4.2 hook and the US hook both ship **Map + instructions**,
**Map only**, and **Instructions only**. The EU source changes the firmware
hook offsets and startup identification while keeping the scene selection and
`showUI` logic. The full host fixture against the archived EU hook source
passed all 108 initial and live scene, speed, ETA and placement combinations,
along with listener setup, renderer reconnect, and teardown. **Map only**
asks for a map without a turn card. The other two modes request a card
rendered by the iPhone into the Alt Screen video.
The separate factory Porsche directions page would need the native
route-guidance bridge, which the wired release does not ship.
[Apple's CarPlay developer guide](https://developer.apple.com/download/files/CarPlay-Developer-Guide.pdf#page=56) ·
[PCM4 native route-guidance research](PCM4_RGI_FEASIBILITY_20261101.md)

The shortest comparison is on the same EU car and iPhone over USB. Enable
the override, select **Map + instructions**, leave the cluster on its map
page, and compare active Apple Maps and Google Maps routes. If either card
is absent, repeat that case in **Instructions only**. Record the iOS and
Google Maps versions, whether the map itself appeared, and which page and mode
were visible. Run **Collect diagnostic logs** while the symptom is present.
Compare `cluster_layout_desired`, `cluster_layout_sent` and
`cluster_layout_acknowledged` in `pcm4-source-health.txt` with the picture
seen in the car. Values 0, 1 and 2 correspond to combined, map only and
instructions only. An acknowledgement records the phone's response to the
scene request. A photo or the tester's observation establishes which pixels
were visible. Apple working with the same mode and device would narrow the
investigation to what changes with the navigation app.

See the [historical on-car audit](PCM4_ON_CAR_TEST_AUDIT_20261214.md), the
[QNX shell audit](PCM4_WIRELESS_QNX_SHELL_AUDIT_20261214.md), and the
[modified CN wireless return](PCM4_MODIFIED_CN_WIRELESS_RETURN_20261214.md).
