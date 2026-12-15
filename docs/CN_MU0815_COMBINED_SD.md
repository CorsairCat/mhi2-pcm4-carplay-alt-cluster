# CN MU0815 CarPlay SD card

Extract the ZIP to the root of SD1. The card targets
`MHI2_CN_POG11_K0816` with software version `0815`. Open
**PCM4_CN_CarPlay** in the Green Engineering Menu while parked.

1. Select **Back up CarPlay recovery files**. Copy the verified directory
   from `pcm4-tests/backups/` off the SD card. It includes the factory DIO
   and HMI launchers, the wired recovery tools and manifest, and the original
   Bluetooth and smartphone integrator binaries. The existing M.I.B.
   system backup menu is also available for a broader unit backup.
2. Select **Install Wired CarPlay + Alt Screen** to install the localized CAR
   settings page and cluster override from stock. **Install Alt Screen
   without CAR page** uses GEM for the same override controls. Both actions
   build on the PCM's working USB CarPlay. Restart after installation. Use
   **Override - OFF** and reconnect CarPlay for center-screen only.
   The CAR settings list lays out all its rows again each time it opens.
3. Select **Test Wireless CarPlay** and restart PCM. Enable the PCM hotspot
   and check pairing, video, audio, touch, reconnect and USB takeover. The
   trial lasts one boot. During that boot, **Install Wireless CarPlay**
   requires a running wireless service, verified hotspot rules and an
   accepted wireless CarPlay session.
   On the R2 GEM update, **Install Wireless CarPlay** starts the check
   in the background. Open **Wireless Install status** for the result.
   The action logs are under `pcm4-tests/logs/wireless-*.txt` on SD1.
   Keep the card inserted and the PCM running until the log confirms
   **Wireless CarPlay enabled for future boots**. A timed-out firewall
   readback leaves the trial unpromoted.

**Reset to Working Wired CarPlay** restores the two saved service binaries
and removes wireless pairing data. Restart afterward. To undo the wired
add-on as well, then select **Restore Stock CarPlay Files** and restart again.
The wired installer and stock restore refuse to run while the wireless
overlay is staged or its trial is still active.
The R2 GEM update uses the same staged trial payload as Full R2. For a
wireless version earlier than Full R2, select **Reset to Working Wired
CarPlay** and restart PCM before staging the trial.

## Risks

- A power loss or interrupted write can leave Bluetooth, USB CarPlay, or
  the PCM interface unavailable. Keep power stable and leave SD1 inserted
  until each action finishes.
- A wireless trial can fail to pair, disconnect, or affect hotspot,
  Bluetooth, or USB operation. The existing PF profile must pass the
  hotspot-rule and readback checks before the trial selects its services.
  The trial opens a dedicated runtime PF anchor when the hotspot is ready.
  Runtime exit and Reset clear the anchor. A full restart reloads the stock
  firewall profile. If preflight rejects the running PF profile, PCM boots
  the saved wired services.
- The alternate screen can fail to render or an HMI hook can crash. Reset
  and restore need a working GEM. Keep a copy of the verified backup off
  the card in case manual recovery is needed.
- The software build and recovery file operations were checked offline.
  Live pairing, the active firewall profile, and display behavior on the
  physical CN PCM still need a parked-car check.
