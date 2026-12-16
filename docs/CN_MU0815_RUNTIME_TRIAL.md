# CN MU0815 wireless trial and saved-firewall install

This SD card is for PCM4 `MHI2_CN_POG11_K0816` / MU0815. It checks for the
exact stock or supported CN Alt Screen DIO binary. If another wireless card
is staged, use that card's **Reset to Working Wired CarPlay** and fully
restart the PCM before staging this version.

1. Select **Test Wireless CarPlay** and fully restart the PCM. The trial uses
   a temporary firewall anchor for one boot. Boot preflight retries empty
   readback or a busy commit up to three total attempts and otherwise falls
   back to wired. The boot log records the length of PF's stdout before saving
   the snapshot and reports a failed or mismatched save separately.
2. With USB unplugged, pair the iPhone and confirm wireless CarPlay opens on
   the center screen. Use **Collect Wireless Evidence** before restarting if
   it stalls. `filter.wired` records the startup readback, `filter.gem` records
   the live rules at collection time, and `firewall-gem.txt` reports the outcome
   of that late read. The trial can expire without editing the four factory
   profiles.
3. On the successful trial boot, select **Install Wireless CarPlay** and
   open **Wireless Install status**. Install requires an accepted session and
   verified live rules. It backs up and verifies the four factory profiles,
   stages the saved profiles, and then enables wireless for future boots.
4. Fully restart. PCM's own firewall loader applies the saved profiles. This
   card verifies the live anchor and rules before starting wireless discovery.
   The saved-profile boot no longer makes the trial's live PF root commit.
5. To go back, select **Reset to Working Wired CarPlay** on this card and
   fully restart. Reset restores the exact saved wired binaries and all four
   factory firewall profiles. Use Reset after an interrupted Install as well.

The saved rules admit selected inbound CarPlay traffic from the IPv4 hotspot
subnet on `uap0`. The factory blacklist and subnet checks precede the anchor.
Saved rules apply across boots until Reset. Live verification or discovery can
still fail on the first installed boot, so confirm wireless CarPlay again
after restarting.
