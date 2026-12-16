# CN K0816 MU0815 Full R2, saved firewall option

Use this SD1 card only on the CN K0816 MU0815 firmware. Keep the temporary-anchor
Full R2 card available on a separate SD card.

1. On the temporary-anchor card, select **Reset to Working Wired CarPlay** and
   restart PCM. Use the saved-firewall card for the remaining steps.
2. Select **Back up CarPlay recovery files** if you have not exported a backup
   yet. The saved-firewall test also backs up all four factory PF profiles under
   `/mnt/persist/pcm4-cn-pf-originals` before editing them.
3. Select **Test Wireless CarPlay** and restart PCM. The test selects wireless
   for one boot. The native network startup loads the saved firewall after
   WLAN setup. The wireless boot dispatchers start independently of PF.
   The runtime waits briefly for the native `/tmp/dhcp.opts` startup marker
   before reading the live root rules and CarPlay anchor. If the marker or
   readback is unavailable, wireless continues with a warning. A readable,
   conflicting ruleset blocks wireless.
4. Connect the phone and complete a wireless CarPlay session. Select
   **Install Wireless CarPlay**, then open **Wireless Install status** to check
   the result. SD1 action logs are under `pcm4-tests/logs/`.
5. To switch back, select **Reset to Working Wired CarPlay** on this card and
   restart PCM before using the temporary-anchor card. **Restore factory CN
   firewall** is also available for firewall-only recovery. It restores the saved
   profiles and takes effect after the next restart.

The test updates `/mnt/system/etc/pf.conf`, `pf.mlan0.conf`, `pf.ppp0.conf`, and
`pf.ecm0.conf` and adds `pcm4-carplay-pf.conf` in the same directory. Factory
blacklists and subnet checks are evaluated before the CarPlay anchor. CarPlay
exceptions apply to IPv4 traffic from the hotspot subnet on `uap0` and stay in
the saved profiles until reset or firewall restore. The test checks the
installed profile bytes against exact CN MU0815 contents and runs a bounded
QNX syntax check of the new anchor before editing anything on `/mnt/system`.
It still requires readable PF state and a completed wireless session to enable
wireless across boots.

A wired-only boot after the one-time trial does not restore the saved firewall
files. Use **Reset to Working Wired CarPlay** to restore them together with the
wired service binaries.
