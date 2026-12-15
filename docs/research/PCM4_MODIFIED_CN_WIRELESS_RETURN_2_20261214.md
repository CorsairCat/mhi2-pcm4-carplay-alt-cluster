# CN on-car evidence from the second modified wireless return

Source is the returned `pcm4-tests-sdcard-return-2.zip`, SHA-256
`a0d45f83de9ad0b8b8c536a45ab8eaa0fd3e6bb17247db2a1199fb6ebf851343`.
The captured AirPlay and NvSS libraries match the CN MU0815 firmware.
The ZIP contains the diagnostic and wired tooling under `pcm4-tests/`.
The modified wireless implementation is inferred from its execution traces.
The audit uses the archive as evidence and makes no build changes.

## Approach and results

| Check | On-car outcome |
| --- | --- |
| Boot and preflight | `wireless-boot-trace.log:1–5` records an earlier wired decision with `wanted=0`. The subsequent trial at lines 6–37 reached PF prepare, committed wireless mode and started the runtime. The collection's process list shows the wireless integrator, Bluetooth service, wrapper, daemon and mDNS process. |
| Hotspot and Bluetooth prerequisites | The modified runtime re-seeded the hotspot configuration twice and waited for a Bluetooth controller address. Autoconfiguration then returned 0, the runtime staged its DIO overlay, and the trace reports `--check-config OK` at lines 39–47. These passes include the modified runtime's own prerequisite handling. The standalone config-check file is empty. A phone joining the hotspot or pairing over Bluetooth is still unverified. |
| Live firewall | The new PF trace shows 100 root rules with the CarPlay anchor reference absent at open time (lines 3–105). The modified path reattached the reference, accepted a difference from its original baseline, passed the anchor syntax check, loaded the full rules file and read back 16 rules before reporting open OK (lines 106–535). This is a runtime anchor test. The saved-profile strategy was not exercised. |
| Wireless startup | The daemon log confirms mDNS readiness over local IPC and loopback listeners. The HMI startup flag arrived and released the first cold-boot gate. The modified runtime forced the car Wi-Fi Internet option and waited 75 seconds for the car uplink. That wait timed out and the log ends as it proceeds on `0x8022`. TX power stayed at 8 dBm after a request for 18 dBm. The return contains no peer connection, completed pairing, accepted CarPlay session or permanent install receipt. |
| Display | All eight installed wired payload identities passed and the Java DB worker reported ready. The early and late HMI captures stayed in context 72, with `ready=false`, and the source, renderer and supervisor health files were absent. No visible wireless projection is evidenced. |
| Staging and reset provenance | The Test, Reset, old PF snapshot, and prerequisite files are byte-for-byte copies of the first return. The reused Test and Reset logs report success with a missing-`date` warning. They establish earlier staging and restoration of the two service files. The second return provides no new post-trial reset or wired connection result. |

## Offline replay of the live PF captures

The repository's current validator accepts the 100-rule root capture for
attachment. Its output equals the captured 101-rule root after reattachment.
Stripping the CarPlay anchor from the post-attachment and post-load snapshots
reproduces the 100-rule input exactly. All 36 later root check snapshots
match the post-load snapshot. The 16 anchor rules read back as eight TCP,
seven UDP and one mDNS rule, exactly matching the current rules file after
expansion of PF's port lists. The earlier empty root snapshot is a separate
reused artifact.

This verifies that the runtime anchor could be attached, loaded and read back
on this CN unit in the modified trial. The original PF prepare snapshot
(`filter.wired`) is missing from the new trace, so the reason the baseline
comparison differed is unknown. The trace records one reattachment at open;
the repeated drift messages compare against the earlier baseline and do not
show 38 live rule changes. The current release requires the prepared baseline
to match and would stop when its anchor is missing at open. Its exact
end-to-end runtime path therefore still needs a live trial.

The next capture should cover the phone attempt after the 75-second fallback.
Record Bluetooth pairing, hotspot association, and accepted CarPlay session
separately, then collect the runtime evidence before reset. For PF diagnosis,
capture the prepare baseline and root readback immediately before open from
the same boot. The successful live load gives no reason by itself to switch
the next trial to saved profiles.

## v18 package follow-up

The separately supplied v18 ZIP has SHA-256
`7a6ac86b19c16e72575521e5fc5b8237b9d8a351d51766700b068ceab0ac1323`.
It passed ZIP CRC, all 249 entries in the outer checksum list, all 20
wireless payload entries, all 20 wired payload entries, and syntax checks
on its wireless shell scripts. Its factory manifest matches the archived
CN MU0815 application files. The returned wired manifests match the v18
package. The second return contains logs and diagnostics, so the actual
deployed wireless script bytes cannot be matched by hash.

The v18 firewall script produces the distinctive reattachment, baseline
drift, full-syntax load and readback records in the second return. It
reconstructs the missing runtime anchor against the current root rules,
checks syntax and reloads the root filter before loading the anchor body.
Its anchor rule file and daemon are byte-identical to our runtime field-check
card. Both validators produced the exact captured 101-rule policy from the
valid 100-rule root snapshot. Only the open-time reattachment was observed
on the car. The overlay also has a periodic reattach/reload path and a
reduced-rule fallback, neither of which appears in this run.

The uploaded implementation accepts broad changes in the root rules after
prepare. Offline, its validator accepted an empty root and an anchor with
unexpected scope. Our validator rejected both. Its text comparison can
also treat unreadable files as equal when both reads produce empty output.
The on-car root snapshots show that the observed fix worked with the stock
safeguards in place. They do not require relaxing those safeguards or
accepting a changed anchor scope.

The v18 runtime also forces the Internet setting and creates local readiness
markers without establishing a working upstream route. The daemon still
logged its 75-second wait and fallback in the second return. That behavior
is separate from the firewall repair. The test and reset wrappers still
call missing `date` for their headings. The permanent install path still
requires the accepted-session marker, which is absent from the return.
The practical change to evaluate in our build is an open-time reattachment
against a fresh root snapshot that passes our existing validator, with
readback and bounded logging.

The [discovery audit](PCM4_CN_WIRELESS_DISCOVERY_AUDIT_20261214.md)
checks the current card's startup gates against the captured hotspot format.
