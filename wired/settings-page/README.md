# PCM CAR CarPlay settings page

Use [the complete installation workflow](../installer/COMPLETE_INSTALL.md). Select
**Install with PCM native UI** directly; it contains the whole override. Restart
PCM after PASS. No separate Stage6 installation is required.

The exact stock CAR settings factory is decorated before screen initialization.
A CarPlay settings entry opens a local full-width ListMenu, temporarily hiding
the vehicle image and stock landing list. Back and screen disconnection restore
the original visibility, title and focus. No global screen/event/model IDs are
allocated; the OEM class names are retained for linkage.

The page provides override enable, cluster mode, speed limit and ETA controls.
The three boolean controls use the stock CheckBoxRenderer with the Porsche
bitmap IDs 1083/1084/1603/1604 and stock 45x46 icon size. The DB worker remains
the persistence owner; a widget's confirmed state is fed into the stock Button
choice state and its FLAG_CHOICE_VALUE_CHANGED renderer notification.

A click queues one bounded asynchronous save. Controls are temporarily disabled
while it runs. Completion posts the stock RunnableEvent to the HMI dispatcher,
which updates the confirmed checkboxes and save result; the worker never changes
widgets. There is no new polling thread or timer. Leaving the page unregisters
the listener, and an already queued event checks the page is still open.

Override enable applies after a CarPlay reconnect, since the phone negotiates
the extra display at connection time. The page explicitly shows this requirement.
Other navigation settings retain the live command path. The status row can reload
settings if the DB is unavailable and refresh the page manually as a fallback.

For center-screen-only CarPlay, open **CAR → CarPlay settings**, turn off
**Cluster CarPlay override**, wait for the save confirmation, and reconnect
CarPlay. Turn the same setting back on and reconnect to restore the cluster stream.

The US MU1476 SD menu can collect a wireless baseline under **Install with PCM
native UI → Wireless CarPlay baseline**. Run parked with the PCM hotspot enabled
and the iPhone unplugged. The action verifies the expected receiver and radio
utility and saves radio status, management-frame information element slot use,
interface state, relevant processes and active hotspot firewall rules under
`pcm4-tests/logs/`. The existing US MU1476 captures cover the hotspot,
firewall and wired receiver. Collect live management-frame slots during the
first wireless acceptance session so the vehicle only needs one planned test
session.

Build both complete Java variants using `bash wired/settings-page/tools/build-all-home.sh`.
It compiles against the exact saved MU1476 stock interfaces, targets Java 1.4,
checks pinned factory/ScreenWidget hashes and ASM control flow, and runs JVM
linkage probes. Production Stage6 entries are retained byte-for-byte in Stage7.

The widget tests cover all 216 valid profiles, native checkbox state, real DB
worker save completion through a simulated UI dispatcher, a blocked flush and
repeat tap, off/on persistence, wide layout, image restoration, attach rollback,
Back and listener cleanup. They do not render the proprietary graphics engine.
The previous page displayed on the vehicle; this revised layout needs a vehicle
visual/input check after installation.
