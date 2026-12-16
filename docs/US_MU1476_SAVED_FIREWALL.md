# US MU1476 Full R2 saved-firewall trial

Use this card on PCM4 `MHI2_US_POG11_K5186_1` / MU1476 with the exact stock
or supported US Alt Screen DIO binary. If an earlier wireless trial is staged,
use its **Reset to Working Wired CarPlay** action and restart PCM first.

1. Extract the ZIP to SD1. In **PCM4_US_CarPlay**, run **Verify SD1 writes**
   and **Back up CarPlay recovery files**. The card also includes the wired
   Alt Screen install and stock CarPlay restore actions.
2. Select **Test Wireless CarPlay** and restart PCM. Test verifies, backs up,
   and stages all four firewall profiles before restart. PCM's own firewall
   loader applies them on the next boot. Wireless verification retries once
   if live readback is unavailable or still shows the stock profile. If
   readback remains unavailable, wireless continues and logs a warning.
   A readable, conflicting ruleset blocks wireless.
3. With USB unplugged, pair the iPhone and confirm a wireless CarPlay session.
   If discovery stalls, run **Collect Wireless Evidence** in the same boot.
   Logs and the GEM-time firewall readback are under `pcm4-tests/logs/` on SD1.
4. During a successful trial boot, select **Install Wireless CarPlay** and
   check **Wireless Install status**. Install requires an accepted session
   and verified live rules before enabling future wireless boots.
5. Select **Reset to Working Wired CarPlay** and restart to restore the wired
   service files and all four factory firewall profiles. **Restore factory US
   firewall** is available for firewall-only recovery, followed by restart.

The one-boot trial can expire while leaving the saved firewall changes in
place. The added rules allow selected CarPlay traffic from IPv4 devices on the
`uap0` hotspot subnet. The factory blacklist and subnet checks still apply.
