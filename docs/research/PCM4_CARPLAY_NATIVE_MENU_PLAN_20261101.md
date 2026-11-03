# Native CarPlay settings in the PCM4 CAR menu: assessment and plan

Assessment date: 2026-11-01. Firmware scope: saved Porsche MU1476 JXE,
SHA256 1eccb000da3ef57e35dec0d59e4b0be5df375b20b41457fcd53f9bca75307a88.
P3300 media-button behavior has not been compared; no matching P3300 image was
inspected for this assessment. These findings do not establish a P3300 fix.

## Outcome

A native CAR settings entry is technically plausible with a narrow HMI patch.
Effort: moderate for adding a visible row; medium-to-high for a usable, robust
page with navigation, persistence and deployment. No compiled menu prototype or
vehicle proof yet. No production source or SD release was changed by this audit.

Proposed destination (new entry, not an existing PCM option):

CAR -> vehicle settings -> CarPlay settings
    Cluster content: Map + turn card / Map only / Turn card only
    Speed limit: On / Off
    Arrival info (ETA): On / Off
    Turn card placement: Automatic / Left / Top / Right

Keep current query defaults until the owner changes them. The first settings
page must represent existing unset speed/ETA policies honestly, rather than
silently choosing a different policy just because the page was opened. A future
steering-wheel mapping can be added separately after event capture; it is not
required to validate this menu.

## What is validated offline

1. The Porsche CAR HMI activator constructs
   de/audi/tghu/car/hmi/porschehigh/CarScreenFactory.
2. CarScreenFactory.createScreen(II)Screen, ROM 0x1c1b870, calls
   CarScreenBag3.carSettingsCar(CarScreenFactory,int)Screen exactly once.
   That call is immediately followed by the method return. This is a candidate
   decoration seam restricted to the vehicle-settings screen.
3. The exact builder is CarScreenBag3.carSettingsCar, ROM 0x1b9630c. It creates
   four generated rows (sport individual, light/visibility, heating/climate,
   locking) in a ListMenu named listMenu, with elementsPerPage=3. Their actual
   visibility is model/coding dependent. A fifth row fits the existing scrolling
   concept; its actual placement/rendering is not yet tested.
4. Widget exposes getChildren(), getWidgetName(), add() and remove(). ListMenu
   exposes add() and native selection/focus machinery. These support traversing
   the returned ScreenWidget tree to locate the list without rewriting the
   entire generated builder. Type/shape checks must precede mutation.
5. Existing row bindings use dedicated events such as 600103, 600023, 600018,
   600033, plus screen/model and condition mappings. A label alone cannot open
   a new screen. Event/model allocation, dispatch and back/history still need
   validation.
6. The project already builds a Java 1.4-compatible addon with guarded ASM
   patches and an on-unit class-loading probe. Reuse this toolchain and package
   approach; it does not prove a newly patched screen factory will load.

Evidence under private/analysis/pcm4-settings-input-20261101:
- car-settings-entry.json: exact builder and decoded instructions.
- menu-injection-seam.json: factory method hash and single call/return seam.
- widget-apis.json: widget interfaces and decoded methods.
- screen-factories.json / menu-views.json: routing and activator evidence.

## Approach

Prefer a small guarded patch immediately after the exact factory call, passing
its returned stock Screen to a local helper and returning that Screen. Locate
listMenu by bounded widget traversal, build one new private row with factory
styling, and attach it before screen initialization. Verify required types,
structure and absence of a duplicate entry. When disabled or when prerequisites
are absent, return the original screen. Construct the row before attachment;
remove only our row if a later recoverable step fails. Do not replace existing
rows or their actions.

The dedicated page should use Porsche/Elektrobit controls and the normal
screen/history system. Avoid replacing the entire CAR settings application.
New screen/event/model/text IDs require a collision check over the saved HMI,
and a confirmed registration mechanism; simply picking a large number is not
sufficient. Screen navigation is the primary unresolved integration gate.

The persistence design is revised after inspecting PCM's native settings store.
Use IStorageAccess / DSI persistence as the authoritative user-preference store,
following the Audi pattern, and publish a bounded RAM snapshot for the existing
native hook to consume. Both GEM and the page must update the same service-backed
values. Do not remount /mnt/app for ordinary user preference writes. Installation
and binary upgrades remain separate operations.

MU1476 has IStorageAccess.getInt/setInt, backed by DSIStorageProvider and
DSIPersistence.readIntTimeout/writeInt/flushSQLDatabase. Its stock FlushValuesDict
has isFlushRequired/isSetupScreenFlushRequired but no register() method; Audi's
added registration mechanism must be ported or an equivalent reviewed flush path
used. Namespace/key allocation and persistence after power loss need validation.
The physical database path has not been traced. Preserve the current file values
through a one-time migration, and establish an early-startup publisher so saved
preferences apply before the user first opens the CAR page. Keep saved/pending/
error states distinct from command acknowledgement or visible rendering proof.
Do not create a second independent preference store or rewrite flash while idle.

## Phased plan and acceptance criteria

| Phase | Work and deliverable | Pass condition |
| --- | --- | --- |
| 1. Freeze exact patch contract | Convert/verify the relevant stock classes, pin class/method hashes, confirm widget access and ID ownership, choose normal screen/history registration | Wrong firmware refuses patch; all existing factory paths retained; relevant APIs resolve in build/probe |
| 2. UI-only prototype | Add one disabled-by-default CarPlay settings row and a read-only information page; no setting writes or renderer control | Class verifier and J9 load probe pass; native page opens, scrolls/selects and returns without altering stock rows |
| 3. Vehicle UI validation | Exercise the inert prototype while stationary, with phone connected/disconnected, repeated entry/back, physical controls/touch and factory popups | No duplicate rows, bad focus, navigation trap, missing labels or HMI restart; original CAR pages remain usable |
| 4. Connect current settings | Add the four controls; migrate current files to native persistence, unify GEM writes, publish RAM state at startup and retain live showUI/keyframe | Page and GEM remain consistent; failed writes report failure; opening the page changes nothing; old defaults retained |
| 5. Offline failure/regression checks | Repeated creation/disposal, missing widget/IDs, duplicate injection, construction failure, rapid changes, failed writer and disconnect/reconnect | No growth in listeners/tasks across re-entry; UI callback stays bounded; native media/rendering behavior stays unchanged |
| 6. Matched candidate release | Bundle the updated addon, probe, scripts, identities and recovery material; install disabled and enable after probe | Reinstall/restore verified; prior working addon recoverable without using the new settings page; first car test checks menu and existing cluster operation |

Phases 2–3 are the decisive feasibility test. Do not combine an unproven menu
prototype with steering-wheel remapping, new media transport, or decoder changes.
If class loading succeeds but native navigation cannot be registered cleanly,
keep the working GEM controls until that specific UI gap is solved.

## Audi comparison

The pinned Audi MHI2Q project already has a native CarPlay settings page entered
from Connection manager -> Options. It uses a custom model bank and screen
factory, choice listeners, text resources and stock HMI persistence. This proves
the broader pattern has been implemented on related MIB software. Its UI uses
de.esolutions.hmi.widgets.audi.*, whereas MU1476 uses
com.elektrobit.hmi.widgets.core.*; its IDs, renderer classes and page registration
cannot be copied as-is. Reuse the idea of a small dedicated settings page and
shared setting logic, not the Audi binary or its IDs.

Primary sources:
- https://github.com/luka-dev/mib2q-carplay-rgi/releases/tag/MHI2Q-2026-10-29
- https://github.com/luka-dev/mib2q-carplay-rgi/blob/df73e061a29c4d996550716987f42a9243daa09a/java_patch/com/luka/carplay/connectivity/CarPlaySettingsUi.java
- https://github.com/harman-f/mhi2_altscreen_carplay/blob/main/docs/status/CURRENT_DEVELOPMENT_STATUS.md

The downloaded Audi source is retained for read-only comparison as
private/analysis/pcm4-settings-input-20261101/audi-CarPlaySettingsUi.java.

## Verified button dispatch and proposed action connection

In MU1476, Button.fireEvent() at ROM 0x958a74 checks its event/model status,
gets the terminal ID and calls Widget.fireSMEvent(terminalID,eventID).
Widget.fireSMEvent() at 0xa40e38 delegates to HMIService.fireSMEvent(II).
The stock CAR rows bind event IDs using setEvent(). Their target action or
screen transition is registered in the factory HMI logic; choosing an arbitrary
ID does not create a callback. The exact new-page registration remains Phase 1.

Proposed speed-limit action after UI registration:
selection -> our Java action handler -> bounded background setting request
-> controlled writer atomically saves speed-limit = on/off in the existing
application directory -> current command worker polls the saved profile
-> showUI(url with showSpeedLimit=yes/no, same cluster UUID)
-> successful SHOW schedules keyframe -> iPhone redraws cluster video.

The new native-page handler/writer connection is not implemented. The existing
GEM writer and hook-side setting/command backend already work offline. Native
UI integration should share/extract that controlled writer into the installed
application rather than calling SD-dependent GEM dispatch paths. It must remain
usable without the SD card after installation, and coordinate concurrent GEM
writes. Merely displaying a new row does not expose an executable shell action.


Persistence investigation: native-storage.json (4 classes, 58 method bodies) and
storage-provider.json (3 classes, 97 method bodies), zero class errors, under the
same private analysis directory. Current shipping release still uses app files;
this plan revision does not migrate settings or modify the SD card.
