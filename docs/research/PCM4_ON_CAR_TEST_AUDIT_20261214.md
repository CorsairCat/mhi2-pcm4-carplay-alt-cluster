# PCM4 on-car test audit for the next wireless trial

The audit scanned 708 distinct nonempty text records up to 2 MiB in 28 returned
card and test archive directories. It then checked the primary traces for the
failures below, the matching engineering notes, the December CN feedback, and
the current CN and US wireless ZIPs. Archive copies of identical logs were
counted once. The October and November PCM evidence applies to the specific
wired or diagnostic builds tested then. The original December CN bundle contains
wired install actions. The separate [modified CN wireless return](PCM4_MODIFIED_CN_WIRELESS_RETURN_20261214.md)
adds on-car evidence of trial startup followed by a reported PF open failure.

| Returned evidence | What to carry forward |
| --- | --- |
| AIO reported GEM activation without readback. Early menu runs also failed to write an SD log. | Verify the live PCM train and that the card's GEM screen opens. The field-check card exposes the previously exercised SD1 write test and, if necessary, local SD1 remount. A firmware update log does not establish working GEM. [GEM findings](../../private/vehicle-diagnostics/20261031-green-menu/FINDINGS.md) |
| The October shell trace isolated missing utilities. The first December CN wired install reached PASS and then failed to remove its lock. The retry hit that stale lock. | The qnx-shell and field-check cards use the corrected cleanup and native helpers. Fully restart to clear a lock left by an older card. Confirm SD and RAM operations with the field-check action before making PCM changes. [Shell audit](PCM4_WIRELESS_QNX_SHELL_AUDIT_20261214.md) |
| The old mock could not create a directory in the shared-memory namespace. Renaming a marker returned errno 18 there. | Keep the paths distinct. Stock CN and US startup mounts a separate QNX4 RAM disk at `/ramdisk` and creates `/ramdisk/var/run`. The new probe tests a real same-directory replacement there, where wireless receipts live. It cannot establish rename or remount behavior on the saved system volume. [October failure trace](../../private/vehicle-diagnostics/20261031-stage0-errno18/entry-stage0.txt) |
| Old installs returned incompatible launcher identities, and some artifact names, epochs, or copied logs did not identify the live boot. The latest CN stock recovery export verifies. | Use the correct train and generation, a separate SD for each strategy, and a verified backup. Record the selected card and action with the returned log. Complete a restart after switching or rolling back, and check the resulting behavior. [Recovery analysis](PCM4_RECOVERY_UPGRADE_20261101.md) |
| Menu19 recorded an open listener and no phone connection. The US stock `carplay0` profiles did not list the tested accessory ports as general new inbound allowances. | Listening, phone pairing, accepted CarPlay session and visible projection are separate milestones. CN wireless uses `uap0`; a US stock port finding is not CN firewall proof. Full R2 promotion still requires an accepted session and live PF readback. [Menu19 returned evidence](../../private/vehicle-diagnostics/20261031-menu19-returned-during-menu20/review.json) · [US firewall review](PCM4_FIREWALL_FIRMWARE_REVIEW_20261031.md) |
| Stage2 logged worker success while the cluster displayed nothing. Stage7 construction later returned a Java null-pointer error despite installation receipts. An older reconnect capture showed decoding active while Java withdrew readiness. | Verify center-screen output and the cluster separately. Open, exit and reopen the CAR settings page before counting it as working. If the cluster drops while the phone still plays, collect before altering geometry, killing processes, or restarting. [Stage2 return](../../private/vehicle-diagnostics/20261031-stage2-no-visible-pattern/review.json) · [Stage6/7 return](../../private/vehicle-diagnostics/20261102-stage6-stage7-return-193530/REVIEW.md) |
| Another return showed source video and good install hashes without a live renderer or a recorded launch attempt. A later r15 return recorded launch/progress but still showed HMI context 72 with readiness false. | Keep installation, process startup, video delivery, and visible cluster readiness distinct. Capture volatile evidence first. Do not infer a crash, memory leak, or firewall failure solely from absent projection. [No-override analysis](PCM4_RETURNED_NO_OVERRIDE_20261101.md) · [r15 return](../../private/vehicle-diagnostics/20261103-r15-return-201035/card/pcm4-tests/logs/19700101-000251-3272831-enabled-collection/health-late/pcm4-hmi-health.txt) |

## One CN trial before deciding whether to switch

1. Use the CN MU0815 temporary-anchor field-check ZIP. In GEM select
   **Verify SD1 writes**, then **Collect Wireless Evidence**. Its
   `preflight.txt` must report PASS before interpreting later missing logs.
   Export **Back up CarPlay recovery files** and confirm working USB CarPlay
   on the center screen and any intended cluster mode.
2. Select **Test Wireless CarPlay** and fully restart PCM. Run the one-boot
   trial. Record whether the hotspot appears, whether the phone pairs,
   whether center-screen CarPlay and audio work, and whether Alt Screen is
   visible when enabled. Reconnect once and check USB takeover if wireless
   works.
3. Run **Collect Wireless Evidence** before Reset or another restart. It
   saves current flags, receipt/PID/socket checks, and up to 160 lines of
   the wireless RAM log, if present, under
   `pcm4-tests/logs/wireless-evidence-*/`. It copies these before running
   the scratch probe and does not call PF. Preserve the existing
   `wireless-*.txt` logs as well. If the failure is limited to the
   cluster or CAR page, also run **Collect diagnostic logs** once the
   immediate wireless evidence is saved.
4. Promote only after a working wireless session. Open **Wireless Install
   status** and wait for the explicit enabled result. If the runtime card
   fails at live PF load, collect first, then reset it and fully restart
   before trying the saved-profile card. A general PF readback failure
   remains a promotion blocker on both cards. For a saved-profile trial,
   use that card to reset so the stock profiles are restored too.

The two new GEM actions add an SD-only write check and a scratch RAM file
probe. They use the previous installed payloads byte for byte. The collector
does not change firewall configuration, start or stop services, or copy
the pairing and environment files. It can run while a wireless installer lock
exists. The SD action can remount SD1 when its actual write probe fails.
The field checks were tested offline, including collection after an injected
rename failure. An on-car trial is still needed to establish actual filesystem,
PF, pairing, and display results.
