# CN MU0815 Wireless CarPlay trial

This SD1 card targets Porsche PCM4 firmware train `MHI2_CN_POG11_K0816` with
software version `0815`. The installer accepts the exact stock DIO binary
and the DIO binary from this project's localized CN wired release. Firmware
with a different binary identity is rejected.

Extract the ZIP directly to the SD card root. Open
**PCM4_Wireless_CarPlay** in the Green Engineering Menu while parked.

1. Select **Test Wireless CarPlay** and fully restart PCM. This saves the
   original Bluetooth and smartphone integrator binaries and stages one
   wireless boot. Another restart returns to wired mode if the trial has
   not been promoted.
2. Enable the PCM hotspot and use your existing center-screen settings. Pair
   the phone. Check video, audio, touch, reconnect, and USB takeover.
3. After a successful trial, select **Install Wireless CarPlay** during that
   same boot to enable future wireless boots.

Select **Reset to Working Wired CarPlay** and restart PCM to restore both
saved binaries and clear the trial's wireless pairing data. The card uses the
existing Chinese user interface and display settings. Keep it available
through the trial so the reset action is accessible.

The firmware checks and install/reset sequence were tested offline. The
parked-vehicle trial is the first check of live pairing, hotspot management
frames, the active firewall rules, and a complete CarPlay session.

## Runtime firewall reattachment field check

If an earlier wireless candidate is staged, use its **Reset to Working
Wired CarPlay** action and fully restart PCM before switching cards. On the
new runtime card, use **Test Wireless CarPlay** and restart. Enable the PCM
hotspot, turn on Wi-Fi and Bluetooth on the iPhone, and leave USB unplugged
for the wireless check. Start pairing from the PCM or select the car in
**Settings → General → CarPlay** when it becomes available. The Wi-Fi
network may appear under the PCM's hotspot name. A Wi-Fi entry by itself
only indicates that the hotspot is advertising. The trial succeeds when
CarPlay opens on the PCM over wireless and the session is accepted.
[Apple CarPlay setup](https://support.apple.com/en-ie/108415)

If the connection fails, use **Collect Wireless Evidence** while PCM is
still on the trial boot. In `pcm4-tests/logs/wireless-evidence-*/`,
`runtime-tail.txt` records PF command failures and reports successful
anchor load and verification. The collector preserves the prepare and
open root snapshots, final root readback, and anchor receipt when present.
The verified baseline for subsequent checks changes only after a
missing anchor is reattached to a validated live root and verified. Use
**Install Wireless CarPlay** only after verifying the session on the center
screen.

## Busy firewall commit during boot

The temporary-anchor card retries `DIOCXCOMMIT: Resource busy` during boot
preflight, up to three total attempts. Each attempt reads and validates the
current stock safeguards before trying to attach the empty anchor. If the
preflight cannot finish, the boot dispatcher selects the saved wired services.
An installed temporary-anchor configuration uses the same preflight on future
boots. A wired fallback on one boot leaves that preference available for the
next boot. The saved-firewall card is a separate installer choice.
