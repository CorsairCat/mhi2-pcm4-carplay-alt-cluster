# CN on-car evidence from a modified wireless card

Source is the returned `pcm4-tests-sdcard-return.zip` attachment, SHA-256
`a01c1c8f3cfea62a3972b476093fc3f857e992d608feb6d0c2d465a485d2fc27`.
Only returned logs and captured identities were used. No returned scripts,
configuration, rules or binaries were incorporated into the build. The
returned AirPlay and NvSS library hashes match the archived CN MU0815
samples and differ from the comparison US and EU samples.

The [second modified return](PCM4_MODIFIED_CN_WIRELESS_RETURN_2_20261214.md)
records successful live firewall loading and daemon startup on a later trial.

| Boundary | Observation and its limit |
| --- | --- |
| GEM and staging | `wireless-test-last.txt:1,36–37,154–178` logs missing `date`, then records target and payload verification calls, copies of the two dispatchers and a successfully staged trial. `wireless-reset-last.txt:57–66` shows both wired services restored and the action returning 0. It asks for a restart and includes no post-restart wired connection result. Our shipped launcher already replaces `date`. |
| On-car storage | The returned mount list shows FAT32 SD1, QNX4 at `/ramdisk`, QNX6 at `/mnt/app` and flash at `/mnt/system`. The returned path list confirms `/tmp` is linked to `/dev/shmem`. Staging and restoration demonstrate writes on the tested app and persistence volumes. They do not exercise the saved-profile card's flash write, remount or recovery path. |
| Boot and service ownership | `wireless-boot-trace.log:1–5` belongs to an earlier wired decision with reset marked. In the later trace, lines 6–37 report a consumed trial, a successful prepare decision, launch of the wireless runtime, and a Bluetooth-address wait. The process capture confirms both wireless service binaries were running when collected. |
| Autoconfiguration | `wireless-autoconf-diag.txt:1–8` records an initial missing hotspot configuration and Bluetooth address. The later trace shows retries and a generated environment, then records daemon configuration check success. The modified run included its own reseeding and DIO overlay steps, so it establishes what was observed in that run only. The current CN build still needs its own autoconfiguration and DIO identity checks on the car. |
| First recorded failure after configuration | `wireless-boot-trace.log:40–44` ends at `cn-firewall open FAILED`. It does not include that call's stderr, exit code, or the failing internal step. The separate `wireless-pf-rules.txt` has no rules under its root/filter heading and only the named anchor under the next heading. It does not establish when the snapshot was taken, whether the read returned success, or which PF rules were active during the failed call. |
| Result | There is no accepted-session receipt, completed phone connection, or permanent wireless install result in this return. The HMI health capture stayed on context 72 with readiness false, and the collector found no projection-runtime health markers. Those display observations do not identify the earlier PF failure. |

I replayed both PF snippets against the shipped CN firewall validator using
only their recorded text. It rejected the empty root and rejected the
anchor-only snippet. The shipped validator requires the stock hotspot
blacklist and subnet fences at the anchor insertion point. An empty or
incomplete snapshot is therefore evidence to collect with its exit status,
rather than a usable firewall baseline.

The next on-car run should keep the existing field-check ZIPs and use
**Collect Wireless Evidence** before resetting or restarting. Keep the
wireless runtime tail and action result from the same boot. The temporary
card needs to show whether its own PF preparation completes and whether its
anchor opens afterward. The saved-profile card remains a comparison for a
live-load failure. It still needs usable PF readback for permanent
promotion. The raw return contains hotspot configuration credentials and
device identifiers. They are omitted from this record.
