# PCM4 native settings and steering-wheel media feasibility

Read-only firmware analysis, 2026-11-01. No production payload or SD change.
Reference JXE SHA256: 1eccb000da3ef57e35dec0d59e4b0be5df375b20b41457fcd53f9bca75307a88.
Reports: private/analysis/pcm4-settings-input-20261101/.

## Native PCM settings

Feasible direction: a CarPlay Cluster entry in the existing CAR settings screen,
opening a dedicated small settings page. This is an HMI extension, not a stock
installable-app API and not an iPhone CarPlay app.

MU1476 evidence:
- de/audi/tghu/car/hmi/Activator.getScreenFactory() at 0x1b2b1ec constructs
  de/audi/tghu/car/hmi/porschehigh/CarScreenFactory.
- Its createScreen() calls the generated CarScreenBag methods including
  carSettingsCar, carSettingsCarAC, and other normal vehicle settings screens.
- de/audi/tghu/settings/hmi/Activator.getScreenFactory() at 0x2aa169c constructs
  SettingsScreenFactory. Its createScreen() dispatches to settingsMain,
  settingsSystem and settingsSysInstrClust among other generated screens.
- These use the existing Porsche HMI screen/widget/model framework. GEM ESD
  menu fragments do not add rows to those ordinary screens.
- CarPorscheActionProxyImpl and SettingsPorscheActionProxy provide stock action
  routing examples. A new entry needs its own widget binding, navigation/back
  behavior, action dispatch and text resources. Merely adding a label is not
  sufficient. No new widget/page registration seam has been runtime tested.

Recommended page: content (combined/map/card), speed limit on/off, arrival info
on/off, card automatic/left/top/right, plus saved/current command status if useful.
Reuse the current persisted settings and showUI/keyframe semantics. Explicit
setting writes must use a serialized writer outside the UI thread and retain
flush/read-only cleanup; coordinate it with GEM's writes. Do not continuously
write flash or run shell remounts on the UI callback thread.

A full top-level launcher application adds more startup/navigation work than a
single entry under an existing settings page. Native settings research on other
MHI2 variants is precedent, not a drop-in Porsche UI implementation:
https://github.com/harman-f/mhi2_altscreen_carplay/blob/main/docs/status/CURRENT_DEVELOPMENT_STATUS.md
Audi MHI2Q also documents a normal MMI Sound effects setting added by its patch:
https://github.com/maxim-smirnov/mhi2-carplay-cluster

## Steering-wheel next/previous track

The firmware already contains the complete HMI media-to-CarPlay command path:

cluster media BAP request -> TerminalModeBAPCombiListener.skip(I)
-> IPlayerModificationListener.skip(direction, count)
-> DSISmartphoneManagerProxy.PlayerModificationListenerProxy
-> active smartphone manager (CarPlayDSIManager)
-> ICarplayDSIController.postButtonEvent(button, state)
-> factory DSI/CarPlay stack -> phone.

Concrete static evidence:
- TerminalModeBAPCombiListener.skip(I), ROM 0x1625604, passes sign (>0 -> true)
  and abs(count) to IPlayerModificationListener.skip(ZI), then skipResult(true).
  This acknowledgement is not proof the phone changed track.
- CarPlayDSIManager.skip(ZI), ROM 0x16b2da0, repeats count times and uses button
  2 for true / 3 for false, with state 1 then state 2 on each iteration. These
  numbers belong to this stock media-controller domain; do not reuse them in
  another HID or UI-button API without checking its contract.
- CarPlayDSIManager.seek(ZZ), ROM 0x16b2d5c, has separate seek start/end behavior.
  resume() at 0x16b2de8 and pause(Z) at 0x16b2e2c likewise send paired events.
- HardKeyListener.keyPressed/keyTyped/keyReleased forward to HardKeyDSIListener.
  HardKeyDSIListener checks audio focus and uses timers/counts for short versus
  held keys. SkipJob.run() ultimately calls the same player skip interface.
- HardKeyListener.isSkippingEnabled(), ROM 0x15fc6cc, returns true for brands
  other than numeric 5; for brand 5 it requires ChoiceModel 4304 == 0. Numeric
  brand identity, model meaning and current on-car value are not established
  by this inspection. Do not remove this gate based on a guess.
- The separate UI-key path in CarplayDSILifecycleController's
  TerminalModeDSIKeyEventsController maps Back, rotary Select, joystick and
  softkeys to DSICarplay.postButtonEvent. It is not the same semantic mapping
  as CarPlayDSIManager's media control; sending an arbitrary UI-right event
  would not establish next-track behavior.

What remains unknown: which physical wheel controls the owner wants to map,
which events those controls produce on this Porsche, whether stock PCM already
forwards them in the active media source/page, and whether cluster navigation
consumes them first. Hardware event capture is required to establish that seam.
No claim that every wheel event reaches the head unit in every cluster page.

Recommended implementation sequence:
1. Observe selected wheel events with bounded logging and no consumption.
2. Match physical short/long press and release to the correct source/context.
3. Reuse existing media skip with count 1 for one selected short press while
   CarPlay is the relevant active media source. Preserve factory handling when
   the mapping is disabled or CarPlay is disconnected.
4. Consume only a mapped event that we handle; avoid triggering stock and custom
   paths simultaneously (double skip). Preserve unrelated volume, phone, voice
   and cluster navigation events. Do not leave a held-key state after disconnect.
5. Test single/rapid/long presses, native sources, calls/Siri, disconnect/reconnect
   and switching cluster pages. Confirm on the phone, not just a DSI ACK.

No new phone port, firewall rule or change to video packet/decoder logic is
needed for ordinary next/previous track. A new settings page can expose the
mapping, but media control and native settings can be developed independently.
Audi's wheel-input hook/consumption design is relevant precedent; its key codes
and classes are not validated for Porsche MU1476:
https://github.com/Allemon/mib2-carplay-rgi-altscreen/blob/main/docs/input/steering-wheel.md

## Inspection coverage

Read-only bounded reader results, all with zero class errors:
- hmi.json: 8 classes, 136 method bodies.
- media-input.json: 7 classes, 42 method bodies.
- player-proxy.json: 3 classes, 39 method bodies.
- carplay-media.json: 16 classes, 124 method bodies.
- menu-views.json: 2 classes, 6 method bodies.
- screen-factories.json: 2 classes, 582 method bodies.
This is static evidence and a proposed design, not a compiled implementation or
vehicle test. Current SD release remains r8-menu20-cluster-options.
