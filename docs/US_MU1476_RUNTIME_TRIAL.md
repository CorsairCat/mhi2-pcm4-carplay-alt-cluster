# US MU1476 wireless trial and saved-firewall install

This SD card is for PCM4 `MHI2_US_POG11_K5186_1` / MU1476. It accepts
the exact stock or supported US Alt Screen DIO binary. If another wireless
card is staged, use that card's **Reset to Working Wired CarPlay** and fully
restart PCM before switching cards.

1. Extract the ZIP to the root of SD1. In **PCM4_US_CarPlay**, run
   **Verify SD1 writes** and **Back up CarPlay recovery files**.
   For the wired add-on and CAR settings page, use **Install Wired
   CarPlay + Alt Screen** and restart before staging wireless. The GEM
   option **Install Alt Screen without CAR page** retains GEM controls.
2. Select **Test Wireless CarPlay**, unplug USB, and fully restart PCM.
   The one-boot trial uses a temporary firewall anchor. Confirm the iPhone
   pairs and opens wireless CarPlay on the center screen.
3. During the successful trial boot, select **Install Wireless CarPlay**.
   Check **Wireless Install status** and restart after the action succeeds.
   Install requires an accepted wireless session and verified live rules
   before it backs up and saves the four US firewall profiles.
4. After restart, check wireless CarPlay with USB unplugged. PCM's factory
   loader applies the saved profiles and the card verifies the live rules.
   Check USB CarPlay separately while wireless is enabled.
5. To revert, select **Reset to Working Wired CarPlay** on this card and
   fully restart. Reset restores the original wired service files and all
   four factory firewall profiles. Use Reset after an interrupted Install.
   To remove the wired add-on as well, use **Restore Stock CarPlay Files**
   after the wireless reset and restart.

If pairing or firewall verification stalls, run **Collect Wireless Evidence**
in the same boot before restarting. The action and evidence logs are in
`pcm4-tests/logs/` on SD1. The hotspot being visible only confirms it is
broadcasting.
