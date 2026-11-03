> Current SD workflow: [Install with or without PCM native UI](../stage6/COMPLETE_INSTALL.md).
> The staged instructions below document the earlier development workflow.

# Stage7: a CarPlay settings subpage in CAR settings

Stage7 builds on Stage6. It adds Java UI overrides only; the full display hook is
the exact Stage6 binary. All Stage5 payloads and recovery files remain on SD.
There are no new action locks and no prior-test/review receipts required to
select the test, add-page or restore actions. Run one installation action at a
time. Binary identity and inactive-renderer checks still report actual errors.

The implementation uses the stock Porsche/Elektrobit widgets and font family.
It decorates only the exact CAR vehicle-settings factory return. It constructs
a native ListMenu subpage and entry before screen initialization. The entry
switches from the stock list to our list inside the existing CAR screen, rather
than allocating an unverified global screen/event/model ID. Existing stock
widgets are retained. A Back row and the stock Back keys (15/41, verified from
KeyEvent.keycode2Text) return to the stock list. On screen disconnection, the
stock list/title are restored. Back dispatch runs after stock popup handling
and its consumed-event check. No other hard key is intercepted.

## Test first, then add

These are recommended steps, not unlock gates. The card must stay inserted.

1. Use existing STOP/DISABLE, then restart PCM before changing loaded binaries.
2. Under **PCM4 Stage7 CAR Page**, choose **INSTALL PAGE CONSTRUCTION TEST**.
   This replaces the addon JAR, leaves the current recognized native hook
   unchanged, and selects test mode. Restart PCM manually.
3. Run **J9 PAGE LINKAGE PROBE**. Then open the normal **CAR > vehicle settings**
   page. There should be no new visible item in construction-test mode.
4. Return to GEM and select **READ PAGE TEST RESULT**. Expect a construction-only
   pass after opening CAR settings. This exercises construction in the live HMI
   context; it does not initialize/render/focus the new page and writes no DB
   preference. Read-only test evidence does not establish full UI correctness.
5. Select **ADD CARPLAY SETTINGS PAGE**, then restart PCM manually. This installs
   the full Stage6 hook and Stage7 addon and selects full DB/page mode. It does
   not start rendering automatically or require a prior test receipt.
6. Open **CAR > vehicle settings > CarPlay settings**. The new entry may require
   scrolling. The subpage provides:
   - Cluster CarPlay override, displayed as [x]/[ ].
   - Cluster mode, cycling both / map / instructions.
   - Show speed limit, on/off.
   - Show ETA, on/off.
   It also has Load/migrate, Refresh and Back actions.
7. If DB settings are not loaded, select **Load / migrate current settings**,
   then **Refresh**. Migration retains existing valid DB settings and otherwise
   copies legacy files. Use Stage6 GEM actions to test DB access independently.
8. Selecting a control queues one request to the Stage6 worker. Select **Refresh**
   after the request completes to see confirmed values/status. The UI does not
   claim a successful save immediately or block the HMI thread on DB access.
   Unknown/unset legacy speed/ETA policies are shown honestly as Phone default;
   selecting either control makes the on/off choice explicit.
9. Enable automatic rendering through **Stage6 > ENABLE STAGE6 AUTO**, restart
   PCM and reconnect CarPlay after the HMI has loaded settings. Override on/off
   takes effect on the next connection; mode/speed/ETA use the live command path.

## Restore

STOP/DISABLE and restart first. **RESTORE STAGE6 FULL BINARIES** removes the UI
override and returns to the Stage6 full addon/hook with saved DB preferences.
Restart PCM. **Stage6 > RESTORE STAGE5 BINARIES** restores the exact Stage5 JAR
and hook and removes both new mode markers. DB preferences remain available for
a later reinstall. Stage5 legacy setting files are not changed by Stage6/7.

## Evidence and limits

Both stock classes are pinned by exact converted-class SHA256. The build
requires one factory seam, two popup-first Back seams and one disconnect seam;
ASM verification checks the modified methods. The Stage7 addon contains all
Stage6 addon entries byte-for-byte. Java 1.4 production compilation and JVM
linkage tests run against the saved stock interfaces. Widget-stub tests cover
construction isolation, duplicate prevention, rollback, labels/all 216 profiles,
focus requests, consumed-popup events, both Back keys and restoration. Stubs
do not validate OEM rendering/input implementation.

No Stage6 or Stage7 runtime vehicle test has occurred yet. The actual page
layout, touch/rotary selection, popup behavior and focus restoration still need
on-car validation. Installation success and the J9 linkage probe do not prove
the entire HMI will initialize or that the page will display correctly.
