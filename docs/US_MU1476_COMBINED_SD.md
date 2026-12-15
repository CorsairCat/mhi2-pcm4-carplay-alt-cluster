# US MU1476 CarPlay SD card

Extract the ZIP to the root of SD1. Open **PCM4_US_CarPlay** in the Green
Engineering Menu while parked.

1. Select **Back up CarPlay recovery files**. Copy the verified folder from
   `pcm4-tests/backups/` off the SD card. It contains the factory DIO and HMI
   launchers, wired recovery tools, and the original Bluetooth and smartphone
   integrator binaries.
2. Select **Install Wired CarPlay + Alt Screen** for the CAR settings page
   and cluster override. **Install Alt Screen without CAR page** keeps the
   override controls in GEM. Restart PCM after installation. Use
   **Override - OFF** and reconnect CarPlay for center-screen only.
3. Select **Test Wireless CarPlay** and fully restart PCM. Enable the PCM
   hotspot. Check pairing, center-screen video, audio, touch, wireless
   reconnect, and USB takeover. The trial lasts one boot. **Install Wireless
   CarPlay** during that boot requires a running wireless service, verified
   hotspot firewall rules, and an accepted wireless CarPlay session.
   On the R2 GEM update, **Install Wireless CarPlay** starts the check
   in the background. Open **Wireless Install status** for the result.
   The action logs are under `pcm4-tests/logs/wireless-*.txt` on SD1.
   Keep the card inserted and this PCM boot running until the log confirms
   **Wireless CarPlay enabled for future boots**. A timed-out firewall
   readback leaves the trial unpromoted.

**Reset to Working Wired CarPlay** restores the original Bluetooth and
smartphone integrator binaries and removes wireless pairing data. Fully
restart PCM afterward. Use **Restore Stock CarPlay Files** and restart
again to remove the wired add-on as well. If an earlier wireless card was
staged, reset and fully restart before staging this version.

Wireless uses a temporary PF anchor on the PCM hotspot. A rejected firewall
preflight selects the saved wired services. Wireless runtime exit and Reset
clear the temporary rules. A full restart reloads the stock firewall profile.

The build and recovery procedures were checked offline. Live pairing,
hotspot compatibility, audio, and USB handoff still need a parked US vehicle
test. Keep the backup available during that test.
