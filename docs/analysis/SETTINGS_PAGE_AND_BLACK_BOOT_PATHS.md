# Settings page and black-boot code paths (CN K0816/MU0815)

> Written 2026-12-18, before 0.7.0: the names here are the old ones (`Cn*` classes → `Pcm4ac*`, `PatchCn*` → `Patch*`, `cn-*` markers → `pcm4ac-*`).

Static analysis only (2026-12-18). Nothing was run on a car or on the emulator. Sources: the working
tree, the shipped CN cards r6f/0.5.0, 0.6.2, 0.6.4, 0.6.5 (jars compared by class hash and `javap`),
and `javap` of the CN stock HMI jar (sha256 `3b38e5f5…`). No field capture of a black boot or of the
missing page exists; every ranking below is by code reasoning and is marked **[verified]** (read in
source/bytecode) or **[inferred]**.

## 0. Version map (what actually differs)

| Version | stage7 add-on jar | stage6 jar | HMI classes that changed vs previous |
|---|---|---|---|
| wired 0.4.2 (reference, "never black") | `42dcef39` | – | has `Stage6Settings`, `StorageAccess`/`DisplayManagerMIB2PorscheHigh`/`CarScreenFactory`/`ScreenWidget` patches, `ProjectionBridge` watchdog, older `Stage7Page` |
| r6f = 0.5.0 | `dd45be68` | `f29c1e26` | + 12 patched `terminalmode` classes (CN SMI patch), `BluetoothDSIListener`, `BTDSIController`, `ServiceManagerImpl`, `CombiBAPListener`, `Cn*`/`Tbt*` helpers, `Stage7Page$Flags`; plus the whole native wireless stack (boot.sh dispatch of btstack/SI) |
| 0.6.0/0.6.1 | `c3d71700` | `f29c1e26` | `Stage7Page*` |
| 0.6.2 | `acc900b9` | `f29c1e26` | only `Stage7Page*` (+`$Cockpit`, `$Popup*`, `Stage7PageArt`) |
| 0.6.3 = 0.6.4 = 0.6.5 | `c48b5021` | `ff0a43b0` | `Stage7Page*` (reasons), `ProjectionBridge`(+`$Request`) (gate), `CnVehicleData*` |

Unchanged from r6f to 0.6.5 **[verified by class hash]**: `Stage6Settings*`, the `StorageAccess` patch,
the `DisplayManagerMIB2PorscheHigh` patch, `CarScreenFactory`/`ScreenWidget` patches, all
`terminalmode` patches, `CnWirelessFix`. `Stage6Settings`, the storage patch and the watchdog are
byte-identical to wired 0.4.2 (watchdog differs only by `pcm4ClusterOwned`).

Scripts: `lsd.sh`, `stage6/action.sh`, `supervisor.sh` identical in all cards. `boot.sh`: 0.5.0 = 0.6.2;
0.6.4 adds the "held Ns" line (`wireless-us/boot.sh:133-134`); 0.6.5 adds `start_bootcard`
(`boot.sh:18-27`). `collect-evidence.sh`: 0.5.0 = 0.6.2 (no page/display capture); 0.6.4 adds
`hmi-display.txt` (`collect-evidence.sh:45-64`).

---

## Part A — the CarPlay settings page

### A1. Stored state that decides it

| Input | Where | Read by | Effect |
|---|---|---|---|
| installed add-on jar (stage7 vs stage6) | `/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar` | J9 bootclasspath (lsd.sh `find jars/`, `-noverify`) | stage6 jar has no `CarScreenFactory`/`ScreenWidget`/`Stage7Page` classes → no hook, no page, **no status file at all** |
| `stage7-page-enabled` | `/mnt/app/root/pcm4-projection/` | `Stage7Page.mode()` (`wireless-us/hmi/Stage7Page.java:43`) | must be exactly `add\n` (or `test\n` = build only, never attach). Written only by `complete.sh stage7-install-all` (`stage6/complete.sh:151`). No shipped card action removes it (card `action.sh` has no page-off; only restore/re-install replace the directory) |
| `stage6-db-enabled` | same dir | `Stage6Settings.attach` (`wired/installer/java/local/pcm4/Stage6Settings.java:42-53`), re-read every 200 ms (`:83`) | must be `full\n` (or `java-test\n`). Otherwise no worker: page still shows, first row "Settings not loaded", every save refused |
| `initialize-settings` | same dir | worker boot (`Stage6Settings.java:140-151`) | only when the DB key is MISSING: write legacy profile (OVERRIDE_ON + bits from files `cluster-view`, `speed-limit`, `arrival-info`, `turn-card-placement`) |
| `enabled` | same dir | `lsd.sh:20-21`; native hook (`native/pcm4_airplay_hook.c:884`) | absent → no `-Dpcm4.cluster.context` → bridge/watchdog off, hook off. **Page unaffected** |
| `autostart` | same dir | native hook only (`pcm4_airplay_hook.c:956`) | no effect on page |
| profile key | stock persistence NS=20547, key 1295253505, value `0x50430000 \| profile` | worker `boot()` | MISSING → not loaded (page: "tap to load" → `migrate`); wrong tag or invalid profile → `db-unavailable`, never loaded; valid → `uiProfile` set |
| probe key 1295253506 / tag 0x60340000 | same NS | GEM `java-test` only | none on page |
| `/tmp/pcm4-db-health` | worker | Collect, bootcard | `session`, `full`, `result` (`ready`, `db-unavailable`, …) |
| `/tmp/pcm4-db-settings-a/-b` | worker `publish()` (`Stage6Settings.java:192-200`) | native hook `pcm4_db_profile` (`native/pcm4_db_snapshot.h`), bit 256 at session setup (`pcm4_airplay_hook.c:167`) | page does not read them; a missing/invalid pair = cluster override off for the next session |
| `/tmp/pcm4-flags-state` | root keeper (cn-iap2-align) | `Stage7Page$Flags` | absent → defaults vehicle 1, eap 0, motion 1, zoom 1, tbt 1; flag rows still shown |
| `/tmp/pcm4-flags-request` | page (`Stage7Page.java:356-376`) | keeper | "QUEUED"/"NOT QUEUED" health line; pending 15 s |
| `/tmp/pcm4-stage7-health` | page | `action.sh stage7-page-result` (all versions), Collect ≥0.6.3, bootcard 0.6.5 | **written only when the stock CAR-settings screen is built** (lazy: first time the user opens it, or a lastmode restore into it) and on later page events |
| profile bits | – | page rows | 256 = cluster override row; `(p&12)==4` speed; `(p&48)==16` ETA; `p&3` view (0 card, 1 map, 2 instruction); 64/128/192 turn placement has no page control |

Page actions and what they write: CLUSTER → `override-on/off` (or `migrate` when not loaded);
view popup → `cluster-card/map/instruction`; SPEED/ETA → `cluster-speed-on/off`, `cluster-eta-on/off`;
each → `store.setInt` + `provider.flush()` + `/tmp/pcm4-db-settings-*` (`Stage6Settings.java:184-200`).
Flag rows write only `/tmp/pcm4-flags-request`. Nothing on the page writes under `/mnt/app`.

### A2. Registration path

`CarScreenFactory.createScreen` → `CarScreenBag3.carSettingsCar(...)` → `Stage7Page.decorate(screen)`
inside a `try/catch Throwable` that discards the exception (`wired/settings-page/tools/PatchStage7.java:32`;
bytecode offsets 1646-1660). The hook is **inside** the stock builder call site, so "the CAR screen was
built before our hook" can only happen if the screen object is reused/re-entered (`Widget.inited` true
or our marker already in the tree) — `carSettingsCar` has exactly one call site in the stock jar
**[verified]**. `decorate` (`Stage7Page.java:63-108`): mode check → `ScreenWidget` check → `inited`/marker
check → `listMenu` lookup → build `Panel` (+`Popup`, `Flags`) and `Entry` → add panel, status label
(to `titleBar` or the screen), popup, entry (rollback + rethrow on failure) → `Cockpit.attach`
(0.6.2+, self-guarded, after the rollback block) → "PASS".

Link check **[verified]**: every class/method/field the 0.6.2 `Stage7Page*` classes reference (332
member refs, 66 classes) resolves against the CN stock jar, so a `NoSuchMethodError`/
`NoClassDefFoundError` from a CN/US API difference is ruled out *if the car's `lsd.jxe` matches that jar*.

### A3. Decision table

"health" = `/tmp/pcm4-stage7-health`. r6f and 0.6.2 write the same lines; they differ in what the
construction does (0.6.2 adds titleBar status label, popup on the screen, cockpit art).

| # | Inputs | Page | r6f / 0.6.2 health | 0.6.3–0.6.5 health | Captured? |
|---|---|---|---|---|---|
| 1 | stage7 jar, flag `add`, DB loaded | shown, rows live | `PASS CarPlay entry attached…` | same + cockpit note | ≥0.6.3 Collect, 0.6.5 bootcard |
| 2 | stage6 jar installed (or stage7 jar not on classpath) | **not shown** | no file | no file | Collect prints "no settings page: stage6 add-on" **only if** `cn-hmi-callback` exists and the card's jars are beside it (`collect-evidence.sh:180-190`); bootcard: nothing |
| 3 | flag missing / other content | **not shown** | **silent, no file** | `OFF page flag missing\|unexpected` | flag presence is in bootcard `== flags` and Collect |
| 4 | flag `test` | not shown (by design) | `PASS construction-only…` | same | yes |
| 5 | screen already `inited` or marker present | **not shown** (if first build was skipped) / no-op (if already attached) | **silent** | `SKIP CAR screen already initialised; entry not attached` (only when marker absent) | yes |
| 6 | screen not a `ScreenWidget` | not shown | `ERROR unsupported screen type` | same | r6f/0.6.2: file written but **not collected** |
| 7 | no `listMenu` / no parent | not shown | `ERROR stock list absent` | same | as 6 |
| 8 | exception while building or adding Panel/Popup/Entry/status label | not shown (rolled back) | `ERROR <exception class>` | same | as 6. **Only the class name; no message, no stack, no step** |
| 9 | Throwable that escapes `Stage7Page` itself (class init/link error of `Stage7Page`, `StackOverflowError`, error thrown by `health()` path) | not shown | **nothing, any version** | **nothing** | **gap**: identical to "CAR settings not opened yet" |
| 10 | CAR settings not opened this boot | n/a | no file | no file | indistinguishable from 2 and 9 |
| 11 | `Cockpit.attach` throws after attach | shown (entry stays) | 0.6.2: `ERROR <class>` although page is attached | same | misleading line |
| 12 | attached but not visible: entry is appended **after** the stock rows (must scroll); 0.6.2+ popup widget added to the screen root, status label to `titleBar` | "not shown" to the user | `PASS…` | `PASS…` | logs say PASS; needs a photo |
| 13 | flag ok, `stage6-db-enabled` ≠ `full` | shown, **wrong state**: "Settings not loaded", taps refused | PASS; `/tmp/pcm4-db-health` absent | same | db-health absence visible in both captures |
| 14 | DB key MISSING and no `initialize-settings` | shown, "tap to load"; tap → `migrate` writes legacy profile | PASS; db-health `result` not `ready` | same | yes |
| 15 | DB key occupied/malformed (wrong tag, invalid bit pair) | shown, **permanently** "not loaded" (15 retries × 2 s then stop) | PASS; db-health `db-unavailable` | same | yes |
| 16 | DB loaded, `/tmp/pcm4-flags-state` absent | shown; flag rows show defaults, taps time out after 15 s | PASS, later `NOT QUEUED`/`QUEUED` | same | yes |
| 17 | `enabled` absent | shown and saves work; cluster bridge off | PASS | PASS | `enabled` presence captured |
| 18 | profile stored but `/tmp/pcm4-db-settings-*` unreadable by the hook | shown correctly; cluster override silently off next session | PASS | PASS | **content of settings-a/-b not captured** (names only) |

### A4. "0.6.2 installed the page (`page=add`) but it is not there" — candidate paths

`page=add` proves only that `complete.sh` wrote the flag and that the stage7 manifest verified at
install time. Ranked:

1. **Row 8 — exception in the construction code added in 0.6.0–0.6.2** (popup, status label into
   `titleBar`, art). It is the only HMI code that changed between the working r6f page and 0.6.2
   **[verified]**; link-level causes are excluded, so it would be a runtime condition of this car's
   screen tree (model/variant-dependent widgets, `titleBar` type, `add` refused by a parent).
   0.6.2 wrote `ERROR <class>` but Collect never read the file. 0.6.3+ still fails the same way
   (construction code unchanged) but captures the line. *Decisive:* `pcm4-stage7-health` in
   `hmi-display.txt` (Collect 0.6.4+) or `snap-*.txt` (0.6.5 bootcard) **after opening CAR > Settings**.
2. **Row 12 — attached but not seen** (PASS logged). Same capture decides; then a photo of the list
   scrolled to the end.
3. **Row 5 — screen reused** (silent in 0.6.2, `SKIP` in 0.6.3+). Needs the stock screen cache to
   hand `createScreen` an initialised widget; not seen in bytecode, kept because the failure is silent.
4. **Row 9 — swallowed at the seam.** No version logs it.
5. **Rows 2/3 — wrong jar or lost flag.** The one 0.6.2-era recovery capture shows the flag and all
   switches present, and `/tmp/pcm4-stage7-health` **absent at ~2 min uptime**; that is compatible
   with rows 2, 9 and 10 only (rows 5 silent-in-0.6.2 and 3 also leave no file, but the flag was
   present). So if CAR settings had been opened in that boot, rows 1/8 are excluded for it and
   rows 5/9/2 move up. Whether it had been opened is not recorded.

Coverage by 0.6.3+: rows 3, 5 now logged; rows 6-8 now collected; **rows 2, 9, 10 still
indistinguishable; row 8 has no detail; row 12 not detectable.**

---

## Part B — main display black at boot, HMI alive

### B1. Every add-on path that can touch the main display at boot

| Path | Code | Acts on main (terminal 0)? | Depends on persisted state? | Phone-off? |
|---|---|---|---|---|
| P1 `DisplayManagerMIB2PorscheHigh.switchContext` patch → `ProjectionBridge.select` | `hmi/src/local/pcm4/ProjectionBridge.java:132-146` | passes terminal 0 through unchanged (0.6.3 only records `mainSeen`) | `enabled` (via lsd.sh property) | inert |
| P2 extra context 900 → displayable 60 in `defineContexts`, no-op listener | `ProjectionBridge.contexts()/listener()` | declared to the native display manager with every boot's context table; stock table has context 60 = displayables {36,19,38}, 72-77 cluster map contexts **[verified]** | `enabled` | present every boot, deterministic |
| P3 watchdog thread | `ProjectionBridge.java:214-234, 243-255` | takes the stock `DisplayManager` monitor 5×/s; reads terminal-1 context; calls `switchContext(raw,1)` **only** when (marker fresh ∧ cluster in 72-77) or cluster is on 900 | `enabled`; `/tmp` marker (RAM) | phone off: monitor + read only, never a switch **[verified]** |
| P4 settings worker | `Stage6Settings.java:140-200` | no display call. Reads NS 20547 from a non-HMI thread during storage start-up, up to 15× every 2 s; write+`flush()` on save | NS 20547 value, `initialize-settings` | every boot |
| P5 page hook in `CarScreenFactory.createScreen` | PatchStage7 | runs on the HMI thread when the CAR-settings screen is built; 0.6.2+ cockpit reads bitmaps and writes 9 PNGs to `/tmp` there | **stock lastmode = Car** if the restore rebuilds that screen at boot | yes |
| P6 `ScreenWidget.keyPressed/keyReleased/disconnecting` hooks → `Stage7Page.back/leaving` | PatchStage7 | called for **every** screen; returns false unless our panel is open | none | yes |
| P7 CN SMI patch: `fix-auto-deactivate` (both `readyForActivation` sites), `fix-stale-gone`, activation timeout 10→30 s, new-device popup skip | `wireless-us/hmi/PatchCnSmi.java:119,134,137,208,227,320`; `CnWirelessFix.java:374-380` | not directly; changes whether stock TerminalMode activates/deactivates a device, and therefore which context the stock TM app asks for on main | stock `activeDevicePreference` (last TM device) and stock lastmode; `wireless_policy.conf` | acts only for a device the SI published as WLAN CarPlay |
| P8 `boot.sh` holds stock `btstack` and `smartphone_integrator` for the boot decision and identity hashing (5/15 s, up to 90 s) | `wireless-us/boot.sh:44-134` | delays the SmartphoneIntegration service the stock startup framework waits for | identity manifest, `enabled`/trial flags under `/mnt/persist/pcm4-wireless` | every boot, phone irrelevant |
| P9 wireless SI/daemon + hook: alt-screen session, cluster stream, video forwarding | native | decides whether a main CarPlay stream exists while the cluster stream runs | profile bit 256 via `/tmp/pcm4-db-settings-*` | needs phone |

### B2. Stock behaviour that matters (bytecode, CN jar)

- **Lastmode** (`hmi_startup.json`): TerminalMode is a *persistent* lastmode app (`lastmode 43`,
  startup domain 37 = SMARTPHONE_INTEGRATION, required state 0x4 OPERABLE); Car = 7, Home = 40, Navi = 5.
  `StartupState.setLastmode` persists immediately (`LastmodeStorage.serializeAndWrite`).
  `StartupState.enqueueLastmodeApp` **does not enqueue the lastmode app start while
  `mustWaitForMU(domain)` is true** (domain not started on the MU); `DomainHandler` has a 20 s
  `startup.max.domain.wait`. What the main screen shows until "Lastmode application is active!" and
  which path re-enqueues after the domain arrives was not traced to the end.
- **TerminalMode device memory**: `AutomaticDeviceActivator` keeps a persisted
  `activeDevicePreference` ("address#type", default `no_lastmode_id`). Porsche config has
  auto-connect off → `LastModeTracker` runs a 20 s window at start: the remembered device is activated
  when ready ("Activate lastmode device"), any other is put on a skipped list and `deactivateDevice()`
  is called — **that call is the one our patch replaces**.
- **DisplayManager**: no persisted context. One monitor; `switchContext` sends and `wait(200)`s on it,
  confirmation does `notifyAll`, a wake without answer logs "trying AGAIN" and re-sends; lock/unlock
  display use `wait(1000)` and one shared `lastCallWasLock`. Before the DSI service is up it buffers
  **one** `(context, terminal)` pair and replays it. Written for a single caller thread.
- **Storage**: `StorageAccess.exitSetupScreen()` itself flushes; `DSIStorageProvider.flush()` checks
  `isStartupCompleted`. Lastmode uses its own `LastmodeStorage`, not NS 20547.

### B3. Candidates, ranked

**1. Stock lastmode / TerminalMode activation state meeting the wireless stack (suspect (a), widened) — most likely [inferred].**
- *Sequence:* shutdown with TerminalMode as lastmode (43) and/or a wireless phone as
  `activeDevicePreference`. Next boot: SI is started late by `boot.sh` (P8) and is our wireless SI;
  the stock startup either holds the lastmode app until domain 37 is operable or starts TerminalMode
  and requests the CarPlay context on main with no main video. With the phone present, the
  activation runs with our changed rules (deactivate skipped for the wireless device, stale
  device-gone dropped, 30 s timeout), the cluster stream starts (override bit 256 set), the main
  stays on a context with nothing to draw → "main black, cluster CarPlay". With the phone absent the
  cluster keeps the stock map → "main black, cluster map". "Once CarPlay appeared on main" = a boot
  where activation completed.
- *Repeats because:* lastmode and `activeDevicePreference` are persisted and are only rewritten
  when another lastmode app becomes active; a black screen keeps the user from changing it.
- *Stops when:* a boot reaches another lastmode app (CarPlay appears and the user leaves to Home/
  Radio), or stock is restored (stock SI, no hold, stock activation rules).
- *Why above (b)/(c):* everything in (b) and (c) shipped byte-identical in wired 0.4.2, which never
  showed it; the 12 `terminalmode` patches and the boot hold are exactly what r6f added. The same
  symptom class ("main blank while the cluster stream runs") was already traced once to a
  TerminalMode device-state race (fix-stale-gone, PROJECT_TRANSFER.md:289-293).
- *Weak point:* the user had just changed a setting, i.e. was in the Car app (lastmode 7), not in
  CarPlay — unless CarPlay was opened again before shutdown. With lastmode 7 see candidate 4.
- *Status:* r6f, 0.6.2, 0.6.4, 0.6.5 all identical (terminalmode patches and boot hold unchanged).
- *Proof/disproof:* `Boot: <service> held Ns` and `Identity:` lines (0.6.3+ `runtime.log`, in
  bootcard `snap-*` and `runtime.txt`); `pcm4-smi-callback.log` lines (auto-deactivate skipped,
  "stale device-gone dropped", activation timeout) — **Collect only, not bootcard**. The persisted
  lastmode, `activeDevicePreference`, domain-37 time and the main terminal's context are **not
  captured anywhere**.

**2. Watchdog as a second caller on the stock DisplayManager monitor (suspect (c)) — possible only with a live phone session.**
- *Sequence:* phone connects during boot; marker fresh → watchdog calls `switchContext(raw,1)` while
  the HMI thread is inside its own `switchContext`/`lockDisplayAndWait` for terminal 0. Both wait on
  the same monitor with shared answer/`lastCallWasLock` state: a confirmation for one caller wakes the
  other ("trying AGAIN", a resend, or an unlock skipped with "not calling unlock because lock was not
  called before") → main context or display lock left wrong while the cluster is on 900.
- *Phone off:* cannot happen — only monitor entry and a read (and, pre-0.6.3, a health-file write
  inside the monitor once a second, which delays but does not change state).
- *Repeats:* no persisted input except the phone reconnecting at the same point of each boot.
- *Status:* r6f/0.6.2: active from ~6 s after HMI start. 0.6.3+: no monitor use until 5 s after the
  first main switch (60 s fallback) and none while idle; the steady-state overlap (take/release
  during a later main switch) remains, as in 0.4.2.
- *Proof:* `pcm4-hmi-health.txt` `phase` (`waiting-manager-lock`/`reading-context` frozen between
  the two Collect reads = stuck), `gate`, `main_seen`, `owned`; `pcm4-hmi.log` "switch requested"/
  "switch readback"/"gate open" times against the black period. `main_seen=0` at 60 s would itself
  show that the main never switched.

**3. Boot hold of btstack/SI by `boot.sh` (new, P8) as a cause on its own.**
- *Sequence:* identity hashing or the boot decision is slow (up to 90 s while `identity.running`);
  domain 37/Bluetooth arrive after the stock startup timeouts (20 s domain wait, 20 s lastmode
  tracking). Feeds candidate 1; alone it would need the stock HMI to leave the main without a
  screen when a required domain is late.
- *Repeats:* while whatever makes the hold long persists (e.g. identity manifest re-hash).
- *Status:* all versions; measured only from 0.6.3. *Proof:* "held Ns" > ~15-20 s on a black boot.

**4. Lastmode = Car restoring the CAR-settings screen through our hook at boot (new, P5).**
- *Sequence:* user changes a setting on our page and shuts down inside CAR settings → lastmode 7
  persisted. If the stock restore rebuilds the last Car screen at boot, `decorate` runs on the HMI
  thread during startup (0.6.2+: with cockpit file I/O). An exception is contained (row 8/9), so a
  black main would need the stock screen to end up unusable after our rollback, or the restore to
  land on our hidden-stock-list state. Our panel state is not persisted, so the panel is not reopened.
- *Fits* "after changing a setting"; *does not explain* "cluster shows CarPlay" by itself.
- *Status:* all versions. *Proof:* `pcm4-stage7-health` present in the **60 s** bootcard snapshot
  without the user having opened CAR settings = the screen was restored at boot.

**5. Profile write + `flush()` from the worker thread (suspect (b)) — least likely.**
- The stored value is read only by our worker; the stock flush is the same call the stock makes on
  leaving a setup screen; lastmode lives in a different store. The only mechanism left is a
  thread-safety fault in `DSIStorageProvider` when our thread reads/writes while the HMI thread
  does (also at every boot, P4). Identical in 0.4.2.
- *Proof:* `pcm4-db-health result=ready` with a sane `session`, and a black boot **after a clean
  boot with no setting change** rules it out; black boots only ever following a save would keep it.

**6. Context 900 in the declared table / single buffered pre-init context (new, P2).** Deterministic
on every boot, so it cannot explain an intermittent multi-boot episode by itself; kept for the
emulator list.

### B4. What 0.6.5 captures and what it does not

Captured: bootcard `snap-060s/180s/300s.txt` (`wireless-us/pcm4-bootcard.sh:132-156`): uptime, flag
presence (incl. `stage7-page-enabled`, `initialize-settings`), `Boot:`/`Identity:` lines,
`pcm4-hmi-health.txt`, `pcm4-stage7-health`, `pcm4-db-health`, `pcm4-flags-state`, marker files,
`pcm4-db-response`, `/tmp` listing; `runtime.txt`, `iap2-align.txt`, `hmi-log.txt`
(`pcm4-bootcard.sh:176-182`). Collect adds the two-reads-10-s-apart check, `hmi-smi.txt`,
`bluetooth-callback.txt`, slog extracts.

Gaps:
1. **No main-terminal state.** Health reports only the cluster terminal's context; nothing reads
   `getCurrentContextID(0)`, the display-lock state or whether a main switch was ever confirmed
   (only `main_seen`).
2. **No stock persisted state:** lastmode / lastmode-audio, TerminalMode `activeDevicePreference`
   (a hash or "set/unset + same-as-current" would do), startup-domain 37 state and time.
3. **No stock HMI log lines** (StartupState "enqueue start of…", "Lastmode application is active!",
   DisplayManager "trying AGAIN"/"not initialized"/"not calling unlock", LastModeHandler lines).
4. **Bootcard omits `pcm4-smi-callback.log`, `pcm4-bt-callback.log`, `pcm4-hook.log`** — the only
   evidence for candidate 1 — and a black boot cannot run Collect from GEM.
5. **`/tmp/pcm4-db-settings-a/-b` content is in neither Collect nor the bootcard** (names only);
   only the blind recovery card copies them (`wireless-us/recover.sh:95`).
6. First snapshot at 60 s; nothing earlier, and health keeps only the latest state (no history of
   `phase` across the boot beyond `pcm4-hmi.log`).
7. Page: seam-level Throwable never logged; `ERROR` carries the class name only; no "hook reached"
   mark; installed jar identity is not in the bootcard and in Collect only when `cn-hmi-callback`
   exists; health absent ≡ screen not opened.
8. The watchdog trace has no line for a main-terminal switch, so P1/P3 overlap cannot be timed.

### B5. Emulator tests to hand over (not run; do not need a phone unless stated)

1. Boot with persisted lastmode = 43 (TerminalMode), no device: stock SI vs our dispatcher holding
   SI 5 s / 20 s / 60 s. Record main context over time and whether "Lastmode application is active!"
   is reached; what the main shows meanwhile.
2. Same with lastmode = 7 after leaving from CAR > Settings: is `carSettingsCar` rebuilt at boot
   (does `/tmp/pcm4-stage7-health` appear without input)?
3. `activeDevicePreference` = a wireless device that the SI publishes late / never / publishes then
   withdraws inside the 20 s lastmode-tracking window, with and without the CN SMI patch; watch for
   a TerminalMode context on main without a stream.
4. Domain 37 reported after the 20 s `startup.max.domain.wait`: does the stock fall back to Home?
5. Watchdog overlap: force marker-fresh during the first main `switchContext` and during
   `lockDisplayAndWait` on r6f's jar; look for "trying AGAIN", skipped unlock, wrong final context.
   Repeat with the 0.6.3 jar to confirm the gate removes it.
6. DSI DisplayManagement registered late (> 5 s): which buffered `(context, terminal)` survives when
   a terminal-1 request follows a terminal-0 request before init.
7. Storage: worker read of NS 20547 during storage start-up and a save + flush concurrent with a
   stock setup-screen exit; compare persisted lastmode before/after.
8. Page: build `carSettingsCar` with the 0.6.2 and 0.6.5 jars for each car model/type the CN
   firmware supports; record the health line (rows 5, 8, 12) and whether the entry is reachable by
   scrolling; force an exception in `Stage7Page.<clinit>` to confirm row 9 is silent.
9. Context table with and without context 900: native display manager accepts both identically.
