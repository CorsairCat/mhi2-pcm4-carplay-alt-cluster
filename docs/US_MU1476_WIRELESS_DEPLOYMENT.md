# US MU1476 Wireless CarPlay trial

This experimental SD1 package targets the US MU1476 Porsche PCM4. It accepts
the exact stock or project alt-screen version of the wired `dio_manager`.
Extract the contents to the SD card root. Open **PCM4_Wireless_CarPlay** in the
Green Engineering Menu.
Run these actions while parked. Have the card available until the trial ends.

## Test Wireless CarPlay

Select **Test Wireless CarPlay**, then fully restart PCM. The action checks the
firmware and card files, saves the two service binaries and stages one wireless
boot. The boot consumes the trial flag before activating wireless. A subsequent
restart starts the wired services unless you select **Install Wireless CarPlay**.

Enable the PCM hotspot and use your existing CarPlay display settings. Pair your
phone and check center-screen video, audio and touch. Disconnect and reconnect
wirelessly. Plug in USB to check wired takeover, then unplug and check wireless
reconnection. The first vehicle run is also the test of live custom-IE slot
selection, hotspot reachability and compatibility with the active firewall.

## Install Wireless CarPlay

After the trial succeeds, select **Install Wireless CarPlay** during the same
boot. The action checks the staged candidate and its running trial state, then
enables it for future boots. You can select reset at any time.

## Reset to Working Wired CarPlay

Select **Reset to Working Wired CarPlay** and restart PCM. The reset disables
wireless startup, verifies and restores the exact pre-trial binaries, and removes
the wireless files and wireless pairing data. The restart reloads the factory
firewall configuration. The existing wired CarPlay settings remain available,
including the CAR page on units with the project alt-screen release. Confirm
that the phone connects over USB after the restart.

The trial uses the US unit's existing Wi-Fi driver. The pairing and connection
checks require the car and phone. Offline checks cover the component builds,
selected native ARM routines and SD install/reset file operations.
